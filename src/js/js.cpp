/*
*  C++ Implementation: js
*
* Description:
*
*
* Author: David Capel <wot.narg@gmail.com>, (C) 2009
*
* Copyright: See COPYING file that comes with this distribution
*
*/


#include "JSRoom.h"
#include "Script.h"

#include "js.h"

#include "../Game.h"


#include "../StringUtil.h"
#include "../SystemUtil.h"
#include "../SQLUtil.h"
#include "../rooms/Room.h"
#include "../utils/ParallelFileLoader.h"

#include <filesystem>
#include <ranges>
#include <boost/filesystem.hpp>


using namespace std;
using namespace tr1;

extern JSEnvironment *env;
extern Descriptor *descriptor_list;
extern sql::Connection gameDatabase;

ScriptImportOperation *ScriptImportOperation::addition = new ScriptImportOperation(0, "Addition", 'A');
ScriptImportOperation *ScriptImportOperation::modification = new ScriptImportOperation(1, "Modification", 'U');
ScriptImportOperation *ScriptImportOperation::deletion = new ScriptImportOperation(2, "Deletion", 'D');

void removeTimeout();
void setupTimeout(bool setScriptEndingTime=true);

JSDepthRegulator::JSDepthRegulator()
{
	JSManager::get()->incDepth();
}
JSDepthRegulator::~JSDepthRegulator()
{
	JSManager::get()->decDepth();
}
bool JSDepthRegulator::canProceed()
{
	return JSManager::get()->getDepth() <= JSManager::MAX_TRIGGER_DEPTH;
}

void JSManager::incDepth() {
	++triggerDepth;
}
void JSManager::decDepth() {
	--triggerDepth;
}
int JSManager::getDepth() {
	return triggerDepth;
}

void JSManager::loadScriptMap()
{
	sql::Row row;
	sql::Query query;
	std::stringstream queryBuffer;

	queryBuffer << " SELECT *"
				<< " FROM `script`";

	query = gameDatabase->sendQuery(queryBuffer.str());

	while(query->hasNextRow())
	{
		row = query->getRow();

		int id = row.getInt("id");
		std::string methodName = row.getString("method_name");

		this->scriptMap[id] = new Script(id, methodName);
	}
}

void JSManager::loadTriggers()
{
	sql::Query query;
	sql::Row row;
	std::stringstream queryBuffer;

	queryBuffer << " SELECT *"
				<< " FROM `scriptTrigger`";

	query = gameDatabase->sendQuery(queryBuffer.str());

	while (query->hasNextRow())
	{
		row = query->getRow();

		int vnum = row.getInt("script_id");
		JSTrigger* trigger = new JSTrigger(vnum);

		trigger->scriptId = row.getInt("script_id");
		trigger->name = row["name"];
		trigger->narg = atoi(row["narg"].c_str());
		trigger->args = row["args"];
		trigger->trigger_flags = atol(row["trigger_flags"].c_str());
		trigger->allowed_flags = atol(row["allowed_flags"].c_str());
		trigger->option_flags = atol(row["option_flags"].c_str());
		mapper[vnum] = trigger;
	}
}

void JSManager::loadScriptsFromFilesystem(const std::string &directoryPath, const bool continuously)
{
	MudLog(BRF, LVL_APPR, TRUE, "Loading scripts - waiting for filesystem scan to complete.");
	do
	{
		std::lock_guard lock(monitorFilesystemRunOnceMutex);

		//if(monitorFilesystemRunOnce)
		//{
			monitorScriptImportTable(gameDatabase, continuously);
		//}
	}
	while(continuously);
}

// New method that does the actual work with already-loaded content:
bool JSManager::loadScriptsFromContent(const std::string& filePath, const std::string &scriptContent)
{
	if (!filePath.ends_with(".js"))
	{
		MudLog(BRF, LVL_APPR, TRUE, "Ignoring non JavaScript file `%s`.", filePath.c_str());
		return false;
	}

	MudLog(BRF, LVL_APPR, TRUE, "Compiling script `%s`", filePath.c_str());

	auto res = env->compile(filePath, scriptContent);

	return res;
}

bool JSManager::loadScriptsFromFile(const std::string &filePath)
{
	size_t fileSize;
	if(!filePath.ends_with(".js"))
	{
		MudLog(BRF, LVL_APPR, TRUE, "Ignoring non JavaScript file `%s`.", filePath.c_str());
		return false;
	}

	FILE *fileHandle = fopen(filePath.c_str(), "r");

	//MudLog(BRF, LVL_APPR, TRUE, "Processing Script File `%s`...", filePath.c_str());

	if(!fileHandle)
	{
		MudLog(BRF, LVL_APPR, TRUE, "JSManager::loadScriptsFromFile() : Failed to open file handle. Errno: %d", errno);
		return false;
	}

	//Determine the file size.
	fseek(fileHandle, 0, SEEK_END);
	fileSize = ftell(fileHandle);
	rewind(fileHandle);

	if (fileSize >= MAX_SCRIPT_LENGTH)
	{
		MudLog(BRF, LVL_APPR, TRUE, "File `%s` exceeds the maximum file size of %llu bytes", filePath.c_str(), MAX_SCRIPT_LENGTH);
		fclose(fileHandle);
		return false;
	}

	// Read directly into the std::string — no intermediate buffer or copy needed
	std::string scriptContent(fileSize, '\0');
	fread(&scriptContent[0], 1, fileSize, fileHandle);

	if (ferror(fileHandle))
	{
		MudLog(BRF, LVL_APPR, TRUE, "There was an error while reading the file.");
		fclose(fileHandle); // BUG FIX: original leaked the handle here
		return false;
	}

	fclose(fileHandle);

	return loadScriptsFromContent(filePath, scriptContent);
}

JSManager::JSManager()
{
	try
	{
		env = new JSEnvironment();
		mapper = std::unordered_map<int, JSTrigger*>();

		triggerDepth = 0;
		server = nullptr;
		nextScriptEventId = 0;

		monitorFilesystemRunOnce = false;

		scriptImportReadQueue = new std::list<ScriptImport *>();
		scriptImportWriteQueue = new std::list<ScriptImport *>();

		this->monitorRepository = game->monitorRepo();

		if(monitorRepository)
		{
			this->monitorSubversionThreadRunning = true;
			monitorSubversionThread = new std::thread(&JSManager::monitorSubversion, this, game->getScriptPullCommand());
		}
	}
	catch(sql::QueryException &queryException)
	{
		MudLog(BRF, LVL_BUILDER, TRUE, "Error loading scripts: %s", queryException.getMessage().c_str());
		exit(1);
	}
}

void JSManager::setupMonitoringThreads()
{
	this->scriptImportThreadRunning = true;
	monitorScriptImportTableThread = new std::thread(&JSManager::monitorScriptImportTable, this, dbContext->createConnection(), true);

	this->monitorFileModificationsThreadRunning = true;
	monitorFileModificationsThread = new std::thread(&JSManager::monitorFileModifications, this, true, false);
}

JSManager* JSManager::get()
{
	static JSManager* _self = nullptr;

	if (!_self)
	{
		_self = new JSManager();
	}

	return _self;
}

void JSManager::monitorScriptImportTable(sql::Connection connection, bool continuous)
{
	std::string queryString;
	
	{
		std::stringstream queryBuffer;
		queryBuffer << " SELECT *"
					<< " FROM `scriptImportQueue`"
					<< " ORDER BY id ASC";

		queryString = queryBuffer.str();
	}

	bool databaseUnavailable = false;

	while(this->scriptImportThreadRunning || !continuous)
	{
		try
		{
			// The background thread owns its connection, so nothing else will
			// replace it after MySQL restarts.
			if(continuous && !connection->isConnected())
			{
				connection = dbContext->createConnection();
				databaseUnavailable = false;
				Log("Script import monitor reconnected to the database.");
			}

			sql::Query query;
			sql::Row row;
			std::vector<unsigned long long> idDeleteQueue;

			query = connection->sendQuery(queryString);
			
			while(query->hasNextRow())
			{
				ScriptImport *scriptImport = getScriptImport(query->getRow());

				if(scriptImport->operation == nullptr)
				{
					delete scriptImport;
					continue;
				}

				Log("Found Script Import. ID: %llu, File Path `%s`, Queued: %s, Operation: %s", scriptImport->id, scriptImport->filePath.c_str(), scriptImport->queuedDatetime.toString().c_str(), scriptImport->operation->getStandardName().c_str());

				scriptImportWriteQueue->push_back(scriptImport);

				idDeleteQueue.push_back(scriptImport->id);
			}

			//If we have something queued up then swap the queues so the other thread can get it.
			if(!scriptImportWriteQueue->empty())
			{
				{
					std::lock_guard<std::mutex> lock(this->scriptImportMutex);

					std::list<ScriptImport *> *temporaryScriptImportList = this->scriptImportWriteQueue;
					this->scriptImportWriteQueue = this->scriptImportReadQueue;
					this->scriptImportReadQueue = temporaryScriptImportList;
				}

				this->scriptImportWriteQueue->clear();

				std::stringstream queryBuffer;

				queryBuffer << " DELETE FROM `scriptImportQueue`"
							<< " WHERE id IN " << SQLUtil::buildListSQL(idDeleteQueue.begin(), idDeleteQueue.end(), false, true);

				connection->sendRawQuery(queryBuffer.str());

				idDeleteQueue.clear();
			}
		}
		catch(sql::QueryException &queryException)
		{
			MudLog(BRF, LVL_APPR, TRUE, "Error while fetching from scriptImportQueue: %s", queryException.getMessage().c_str());
		}
		catch(sql::ConnectionException &connectionException)
		{
			// Report each outage once, not on every retry.
			if(!databaseUnavailable)
				Log("Script import monitor cannot reach the database: %s", connectionException.getMessage().c_str());
			databaseUnavailable = true;
		}
		catch(std::exception &e)
		{
			MudLog(BRF, LVL_APPR, TRUE, "Error while fetching from scriptImportQueue: %s", e.what());
		}
		catch(...)
		{
			MudLog(BRF, LVL_APPR, TRUE, "Error while fetching from scriptImportQueue: Unknown");
		}

		if(!continuous)
			break;
		
		std::this_thread::sleep_for(std::chrono::seconds(5));
	}
}

void printSubversionInfoMap(const std::map<std::string, std::string> &subversionInfoMap)
{
	for(auto iter = subversionInfoMap.begin();iter != subversionInfoMap.end();++iter)
	{
		MudLog(BRF, LVL_APPR, TRUE, "subversionInfoMap[\"%s\"] = `%s`", (*iter).first.c_str(), (*iter).second.c_str());
	}
}

void JSManager::monitorSubversion(const std::string &scriptPullCommand)
{
	while(monitorSubversionThreadRunning)
	{
		try
		{
			std::string output = SystemUtil::processCommand(scriptPullCommand);
			
			std::this_thread::sleep_for(std::chrono::seconds(1));
		}
		catch(std::exception &e)
		{
			MudLog(BRF, LVL_APPR, TRUE, "Exception in repository monitoring thread: %s", e.what());
		}
		catch(...)
		{
			MudLog(BRF, LVL_APPR, TRUE, "Unknown exception thrown in repository monitoring thread.");
		}
	}
}

ScriptImport *JSManager::getScriptImport(const sql::Row &row) const
{
	ScriptImport *scriptImport = new ScriptImport();

	scriptImport->id = MiscUtil::convert<unsigned long long>(row.getString("id"));
	scriptImport->filePath = row.getString("file_path");
	scriptImport->queuedDatetime = DateTime(row.getTimestamp("queued_datetime"));
	scriptImport->operation = ScriptImportOperation::getEnumByValue(row.getInt("operation"));

	return scriptImport;
}

JSTrigger* JSManager::getTrigger(int vnum)
{
	// check to see if it's loaded.
	if (auto it = mapper.find(vnum); it != mapper.end())
		return it->second;
	else
	{
		JSTrigger* trigger = new JSTrigger(vnum);
		trigger->setFlag(JS::SPEECH);
		trigger->narg = 100;
		trigger->allowed_flags = Q_BIT(JS::ALLOW_NOT_SELF) | Q_BIT(JS::ALLOW_PLAYER);
		mapper[vnum] = trigger;
	}
	return mapper[vnum];
}

std::vector<JSTrigger*> JSManager::searchTrigger(std::string name)
{
	std::vector<JSTrigger*> results;
	auto iter = mapper.begin();
	for(; iter != mapper.end(); ++iter)
	{
		if (isname(name, iter->second->name.c_str()))
			results.push_back(iter->second);
	}

	return results;
}


bool JSManager::triggerExists( const int vnum )
{
	return (mapper.count( vnum ) != 0);
}

void JSManager::deleteTrigger(JSTrigger* t)
{
	if( !t )
		return;

	if( mapper.count(t->vnum) == 0 )
		return;

	std::stringstream QueryBuffer;

	QueryBuffer << " DELETE FROM `scriptTrigger`"
				<< " WHERE id = " << t->vnum << ";";
	
	try {
		gameDatabase->sendRawQuery( QueryBuffer.str() );
	}
	catch( sql::QueryException &e ) {
		MudLog(NRM, LVL_APPR, TRUE, "Failed to send JSTrigger deletion query for #%d : %s", t->vnum, e.getMessage().c_str());
		return;
	}
}

int JSManager::saveTrigger(JSTrigger* t)
{
	if (!t)
		MudLog(BRF, LVL_BUILDER, TRUE, "Null ptr to trigger passed to saveTrigger(). Bad news!");

	JSTrigger * trig;
	// if there is nothing there, we just set this as the trigger
	if (mapper.count(t->vnum) == 0)
	{
		mapper[t->vnum] = t;
		trig = t;
	}

	else if (mapper[t->vnum] != t) // we have a new trigger, so we overwrite the old one.
	{
		JSTrigger* old = mapper[t->vnum];
		//      cout << " overwriting " << old << " with " << t << endl;
		*old = *t;
		delete t;
		trig = mapper[old->vnum];
	}
	else
	{ 
		trig = t;
	} // nothing to do with the map, since it hasn't been modified.

	try
	{
		stringstream s;
			s	<< " REPLACE DELAYED INTO `scriptTrigger` ("
				<< "   `name`,"
				<< "   `narg`,"
				<< "   `args`,"
				<< "   `trigger_flags`,"
				<< "   `allowed_flags`,"
				<< "   `id`,"
				<< "   `script_id`,"
				<< "   `option_flags`"
				<< " ) VALUES ("
				<< sql::escapeQuoteString(trig->name) << ","
				<< trig->narg << ","
				<< sql::escapeQuoteString(trig->args) << ","
				<< trig->trigger_flags << ","
				<< trig->allowed_flags << ","
				<< trig->vnum << ","
				<< trig->scriptId << ","
				<< trig->option_flags
				<< " );";

		std::string tempstring = s.str();
		//cout << tempstring << endl;
		gameDatabase->sendRawQuery(tempstring);
	}
	catch (sql::QueryException &e)
	{
		MudLog(BRF, LVL_APPR, TRUE, "Error saving JS Script %d : %s", trig->vnum, e.getErrorMessage().c_str());
		e.report();
		return -1;
	}

	return 1;
}

void JSManager::addDelayed(std::shared_ptr<JSInstance> instance, int pulses)
{
	// if this is called from the heartbeat function, adding it to the
	// front guarentees that it won't be called twice in the same heartbeat.
	// Not that one extra heartbeat would matter...
	scripts.push_front(make_pair(pulses, instance));
}

int JSManager::execute_timer(std::shared_ptr<JSInstance> instance, bool success)
{
	return env->execute_timer(instance, success);
}
flusspferd::value JSManager::executeExpression(const std::string &expression)
{
	return env->executeExpression(expression);
}

void JSManager::gc()
{
	if( env ) {
		env->gc();
	}
}
__int64 JSManager::getGC_Count()
{
	return (env ? env->getGC_Count() : 0);
}
__int64 JSManager::timeSinceLastGC()
{
	return (env ? env->timeSinceLastGC() : 0);
}

void JSManager::heartbeat()
{
	static __int64 pulses=0;
	++pulses;

	if( !( pulses % (10 * PASSES_PER_SEC) ) ) {
		JSManager::get()->gc();
	}
	list<pair<int, std::shared_ptr<JSInstance> > >::iterator iter = scripts.begin();
	for( ; iter != scripts.end() ; )
	{
		--(iter->first);
		if (iter->first == 0)
		{
			env->execute(iter->second);
			scripts.erase(iter++);
		}
		else
			++iter;
	}

	// Also, execute the event handling script
	runTimeouts();

	// Process script imports.
	processScriptImports();
}

void JSManager::monitorFileModifications(bool continuous, bool useMainDatabaseConnection)
{
	bool databaseUnavailable = false;

	while(monitorFileModificationsThreadRunning || !continuous)
	{
		std::chrono::seconds delay(1);

		try
		{
			sql::Connection connection = useMainDatabaseConnection ? gameDatabase : dbContext->createConnection();

			if(databaseUnavailable)
			{
				databaseUnavailable = false;
				Log("Script file monitor reconnected to the database.");
			}

			sql::BatchInsertStatement batchInsertStatement(connection, "scriptImportQueue", 3000);

			batchInsertStatement.addField("file_path");
			batchInsertStatement.addField("queued_datetime");
			batchInsertStatement.addField("operation");

			batchInsertStatement.start();

			int numberOfImports = checkFileModifications("scripts/", "scripts/", batchInsertStatement);

			if(numberOfImports > 0)
			{
				batchInsertStatement.finish();
			}

			{
				std::lock_guard<std::mutex> lock(monitorFilesystemRunOnceMutex);
				monitorFilesystemRunOnce = true;
			}
		}
		catch(sql::QueryException &queryException)
		{
			MudLog(BRF, LVL_BUILDER, TRUE, "Error importing scripts: %s", queryException.getMessage().c_str());
			delay = std::chrono::seconds(5);
		}
		catch(sql::ConnectionException &connectionException)
		{
			// Report each outage once, not on every retry.
			if(!databaseUnavailable)
				Log("Script file monitor cannot reach the database: %s", connectionException.getMessage().c_str());
			databaseUnavailable = true;
			delay = std::chrono::seconds(5);
		}

		if(!continuous)
			break;

		// Wait after failures too. Retrying a refused connection without a delay
		// spins thousands of times per second.
		std::this_thread::sleep_for(delay);
	}
}

int JSManager::checkFileModifications(const std::string& scriptsDirectory,
                                      const std::string& directoryPath,
                                      sql::BatchInsertStatement& batchInsertStatement)
{
    const std::string encodedDate = sql::encodeDate(time(nullptr));
    int numberOfImports = 0;
	time_t now = time(nullptr);

    for (const auto& entry : std::filesystem::directory_iterator(directoryPath))
    {
        const auto& iterPath = entry.path();
        const std::string iterPathString = iterPath.string();

        if (entry.is_directory())
        {
            numberOfImports += checkFileModifications(scriptsDirectory, iterPathString, batchInsertStatement);
            continue;
        }

        if (!iterPathString.ends_with(".js"))
        {
            continue;
        }

        auto fileTime = entry.last_write_time();
        auto sysTime = std::chrono::clock_cast<std::chrono::system_clock>(fileTime);
        std::time_t lastModifiedTime = std::chrono::system_clock::to_time_t(sysTime);

        ScriptImportOperation* importOperation = nullptr;

        auto it = filePathToLastModifiedMap.find(iterPathString);
        if (it == filePathToLastModifiedMap.end())
        {
	        importOperation = ScriptImportOperation::addition;
        }
        else if (it->second < lastModifiedTime)
            importOperation = ScriptImportOperation::modification;

        if (importOperation != nullptr)
        {
            Log("File `%s` modification detected: %c", iterPathString.c_str(), importOperation->getCharCode());

            std::string_view relativeFilePath(iterPathString);
            if (relativeFilePath.starts_with(scriptsDirectory))
                relativeFilePath.remove_prefix(scriptsDirectory.size());

            batchInsertStatement.beginEntry();
            batchInsertStatement.putString(std::string(relativeFilePath));
            batchInsertStatement.putString(encodedDate);
            batchInsertStatement.putInt(importOperation->getValue());
            batchInsertStatement.endEntry();

            filePathToLastModifiedMap[iterPathString] = lastModifiedTime;

            ++numberOfImports;
        }
    }

    return numberOfImports;
}

void JSManager::processScriptImports()
{
    std::list<ScriptImport*> scriptImportsToProcess;

    // Copy everything from the read queue to our local queue.
    {
        std::lock_guard lock(this->scriptImportMutex);

        if (!this->scriptImportReadQueue->empty())
        {
            ranges::copy(*this->scriptImportReadQueue, std::back_inserter(scriptImportsToProcess));
            this->scriptImportReadQueue->clear();
        }
    }

    // Collect all file paths that need loading.
    // Map each path back to its ScriptImport so we can process after loading.
    std::vector<std::string> filePaths;
    std::vector<ScriptImport*> importsToLoad;

    for (ScriptImport* scriptImport : scriptImportsToProcess)
    {
        if (scriptImport->operation->getValue() == ScriptImportOperation::deletion->getValue())
        {
            MudLog(BRF, LVL_BUILDER, TRUE, "Ignoring deletion operation.");
            delete scriptImport;
            continue;
        }

        std::string fullPath = std::string("scripts/") + scriptImport->filePath;
        filePaths.push_back(fullPath);
        importsToLoad.push_back(scriptImport);
    }

    if (!filePaths.empty())
    {
        ParallelFileLoader loader(16);
        loader.submit(std::move(filePaths));
        loader.wait();
    	std::string priorityScriptPath = "scripts/lib/util/LoDash-2.4.1.js";
    	auto priorityScriptContent = loader.take(priorityScriptPath);
		if (priorityScriptContent && priorityScriptContent->ok())
    	{
    		this->loadScriptsFromContent(priorityScriptPath, priorityScriptContent->content);
    	}

        // Process the loaded results.
        for (ScriptImport* scriptImport : importsToLoad)
        {
            std::string fullPath = std::string("scripts/") + scriptImport->filePath;

        	if (fullPath == priorityScriptPath)
        	{
			delete scriptImport;
        		continue;
        	}

            if (auto result = loader.take(fullPath))
            {
                if (result->ok())
                {
                    this->loadScriptsFromContent(fullPath, result->content);
                }
                else
                {
                    MudLog(BRF, LVL_BUILDER, TRUE,
                           "Failed to load `%s`: %s",
                           fullPath.c_str(), result->errorMessage().c_str());
                }
            }

            delete scriptImport;
        }
    }
}

void JSManager::bootScriptsDirectly(const std::string& scriptsDirectory)
{
	// Walk the filesystem and submit each file to the parallel reader as it's
	// discovered. This overlaps directory traversal with file I/O — the 16
	// reader threads start loading files while the walk is still in progress.
	// We skip last_write_time() to avoid per-file stat() calls across the
	// Docker VirtioFS boundary; boot time is used as the baseline instead.
	std::vector<std::string> filePaths;
	std::time_t bootTime = time(nullptr);

	ParallelFileLoader loader(16);

	for (const auto& entry : std::filesystem::recursive_directory_iterator(scriptsDirectory))
	{
		if (!entry.is_regular_file())
			continue;

		const std::string pathStr = entry.path().string();

		if (!pathStr.ends_with(".js"))
			continue;

		filePaths.push_back(pathStr);
		loader.submit(pathStr);
	}

	MudLog(BRF, LVL_APPR, TRUE, "Boot: found %zu script files.", filePaths.size());

	// Block until all file reads are complete.
	loader.wait();

	// Compile LoDash first since other scripts depend on it.
	std::string priorityScriptPath = scriptsDirectory + "lib/util/LoDash-2.4.1.js";
	if (auto result = loader.take(priorityScriptPath))
	{
		if (result->ok())
		{
			this->loadScriptsFromContent(priorityScriptPath, result->content);
		}
		else
		{
			MudLog(BRF, LVL_BUILDER, TRUE, "Failed to load priority script `%s`: %s",
			       priorityScriptPath.c_str(), result->errorMessage().c_str());
		}
	}

	// Compile all remaining scripts.
	for (const auto& path : filePaths)
	{
		if (path == priorityScriptPath)
			continue;

		if (auto result = loader.take(path))
		{
			if (result->ok())
			{
				this->loadScriptsFromContent(path, result->content);
			}
			else
			{
				MudLog(BRF, LVL_BUILDER, TRUE, "Failed to load `%s`: %s",
				       path.c_str(), result->errorMessage().c_str());
			}
		}
	}

	// Use boot time as baseline for all files. The background monitoring thread
	// will only detect files modified after this point.
	for (const auto& path : filePaths)
	{
		filePathToLastModifiedMap[path] = bootTime;
	}

	// Signal that the initial filesystem scan is complete.
	{
		std::lock_guard<std::mutex> lock(monitorFilesystemRunOnceMutex);
		monitorFilesystemRunOnce = true;
	}

	MudLog(BRF, LVL_APPR, TRUE, "Boot: all scripts compiled.");
}

std::list< JSTrigger* > JSManager::triggersInRange( const int lo, const int hi )
{
	std::list< JSTrigger * > myList;
	for(auto& val : mapper | views::values)
	{
		if( val->vnum >= lo && val->vnum <= hi )
		{//Insert in the right spot...
			bool found = false;
			for( auto jIter = myList.begin();jIter != myList.end();++jIter )
			{
				if( (*jIter)->vnum > val->vnum ) {
					found = true;
					myList.insert( jIter, val );
					break;
				}
			}
			if( !found ) {
				myList.push_back( val );
			}
		}
	}
	return myList;
}

void JSManager::handleExtraction( JSBindable *ptr )
{
	list<pair<int, std::shared_ptr<JSInstance> > >::iterator iter = scripts.begin();
	Character *c;
	Object *o;
	Room *r;

	c = dynamic_cast<Character*>(ptr);
	o = dynamic_cast<Object*>(ptr);
	r = dynamic_cast<Room*>(ptr);

	/* Kill any script whose owner is this object */
	for( iter = scripts.begin();iter != scripts.end(); )
	{
		if( c && is_native<JSCharacter>( (*iter).second->self.to_object() )
			&&  c== get_native<JSCharacter>( (*iter).second->self.to_object() ).toReal() )
		{
			iter = scripts.erase( iter );
		}
		else if( o && is_native<JSObject>( (*iter).second->self.to_object() )
			&&       o== get_native<JSObject>( (*iter).second->self.to_object() ).toReal() )
		{
			iter = scripts.erase( iter );
		}
		else if( r && is_native<JSRoom>( (*iter).second->self.to_object() )
			&&       r== get_native<JSRoom>( (*iter).second->self.to_object() ).toReal() )
		{
			iter = scripts.erase( iter );
		}
		else
			++iter;
	}
	deleteValue( ptr );
}

extern bool keepTriggerOperationalCallbackFunctionAlive;
extern std::mutex keepTriggerOperationalCallbackFunctionAliveMutex;
extern std::thread triggerOperationalCallbackThread;

JSManager::~JSManager()
{
	{
		std::lock_guard<std::mutex> lock(keepTriggerOperationalCallbackFunctionAliveMutex);
		keepTriggerOperationalCallbackFunctionAlive = false;
	}
	triggerOperationalCallbackThread.join();

	std::unordered_map<int, JSTrigger*>::iterator iter = mapper.begin();
	for( ; iter != mapper.end(); ++iter)
	{
		delete iter->second;
	}

	//We need to kill our script import thread.
	this->scriptImportThreadRunning = false;
	this->monitorScriptImportTableThread->join();
	delete this->monitorScriptImportTableThread;

	//Clean up whatever may still be queued up, and then the queues themselves.
	while(!this->scriptImportReadQueue->empty())
	{
		delete this->scriptImportReadQueue->front();
		this->scriptImportReadQueue->pop_front();
	}

	while(!this->scriptImportWriteQueue->empty())
	{
		delete this->scriptImportWriteQueue->front();
		this->scriptImportWriteQueue->pop_front();
	}

	delete this->scriptImportReadQueue;
	delete this->scriptImportWriteQueue;

	//Clean up the subversion monitoring thread.
	if(monitorRepository)
	{
		this->monitorSubversionThreadRunning = false;
		this->monitorSubversionThread->join();
		delete this->monitorSubversionThread;
	}

	this->monitorFileModificationsThreadRunning = false;
	this->monitorFileModificationsThread->join();
	delete this->monitorFileModificationsThread;

	for(auto iter = scriptMap.begin();iter != scriptMap.end();++iter)
	{
		delete (*iter).second;
	}

	if (this->server)
		delete server;

	// Destroy suspended instances and callback roots while their context lives.
	scripts.clear();
	for (ScriptEvent *event : scriptEvents) delete event;
	scriptEvents.clear();
	clearJSValueCache();
	delete env;
	env = nullptr;
	::env = nullptr;
}

Script *JSManager::getScript(int scriptId)
{
	auto iter = this->scriptMap.find(scriptId);
	
	return iter == scriptMap.end() ? nullptr : this->scriptMap[scriptId];
}

void JSManager::addScriptEvent(ScriptEvent *scriptEvent)
{
	this->scriptEvents.push_back(scriptEvent);
}

unsigned int JSManager::getNextScriptEventId()
{
	return nextScriptEventId++;
}

void JSManager::runTimeouts()
{
	std::vector<ScriptEvent *> scriptEventsToExecute;
	
	//We must first put all events that we are to execute into a separate queue.
	//This is because the callbacks themselves may alter the permanent queue.

	for(auto iter = scriptEvents.begin();iter != scriptEvents.end();)
	{
		ScriptEvent *scriptEvent = (*iter);
		if(--scriptEvent->pulses == 0)
		{
			scriptEventsToExecute.push_back(scriptEvent);
			iter = scriptEvents.erase(iter);
		}
		else
			++iter;
	}

	//Now go through the temporary queue and execute each callback.
	for(ScriptEvent *scriptEvent : scriptEventsToExecute)
	{
		try
		{
			setupTimeout();
			// The owning local wrapper protects the event across callback execution.
			flusspferd::object eventObj = flusspferd::global().get_property(scriptEvent->propertyName).get_object();
			flusspferd::value args = eventObj.get_property("arguments");
			eventObj.call("callback", args);
			removeTimeout();
		}
		catch(flusspferd::exception &e)
		{
			MudLog(NRM, LVL_BUILDER, TRUE, "Error in the runTimeouts() callback: %s", e.what());
		}

		removeTimeout();

		//Failure above should not prevent the next operation from occurring. Therefore we throw it into its own try/catch block.
		try
		{
			//Unroot the event.
			flusspferd::global().delete_property(scriptEvent->propertyName);
		}
		catch(flusspferd::exception &e)
		{
			MudLog(NRM, LVL_BUILDER, TRUE, "Error in runTimeouts() : Could not delete script event property %s : %s", scriptEvent->propertyName.c_str(), e.what());
		}

		delete scriptEvent;
	}
}

std::map<int, Script*>::const_iterator JSManager::getScriptMapStartIterator() const
{
	return scriptMap.begin();
}

std::map<int, Script*>::const_iterator JSManager::getScriptMapEndIterator() const
{
	return scriptMap.end();
}

Script *JSManager::getScriptByMethodName(const std::string &methodName, bool caseSensitive)
{
	for(auto iter = scriptMap.begin();iter != scriptMap.end();++iter)
	{
		Script *script = (*iter).second;

		if(caseSensitive)
		{
			if(methodName == script->getMethodName())
				return script;
		}
		else
		{
			if(!str_cmp(methodName, script->getMethodName()))
				return script;
		}
	}

	return nullptr;
}

void JSManager::putScript(sql::Connection connection, Script *script)
{
	std::stringstream sqlBuffer;

	if(script->isNew())
	{
		sqlBuffer	<< " INSERT INTO script("
					<< "   `method_name`,"
					<< "   `created_by_user_id`,"
					<< "   `created_datetime`,"
					<< "   `last_modified_by_user_id`,"
					<< "   `last_modified_datetime`"
					<< " ) VALUES ("
					<< sql::escapeQuoteString(script->getMethodName()) << ","
					<< script->getCreatedByUserId() << ","
					<< sql::encodeQuoteDate(script->getCreatedDatetime().getTime()) << ","
					<< script->getLastModifiedByUserId() << ","
					<< sql::encodeQuoteDate(script->getLastModifiedDatetime().getTime())
					<< " )";

		connection->sendRawQuery(sqlBuffer.str());

		script->setId(connection->lastInsertID());
	}
	else
	{
		sqlBuffer	<< " UPDATE script SET"
					<< "   method_name = " << sql::escapeQuoteString(script->getMethodName()) << ","
					<< "   created_by_user_id = " << script->getCreatedByUserId() << ","
					<< "   created_datetime = " << sql::encodeQuoteDate(script->getCreatedDatetime().getTime()) << ","
					<< "   last_modified_by_user_id = " << script->getLastModifiedByUserId() << ","
					<< "   last_modified_datetime = " << sql::encodeQuoteDate(script->getLastModifiedDatetime().getTime())
					<< " WHERE id = " << script->getId();

		connection->sendRawQuery(sqlBuffer.str());
	}
}

void JSManager::addScriptToMap(Script *script)
{
	scriptMap[ script->getId() ] = script;
}

void JSManager::deleteScriptCompletely(sql::Connection connection, const int scriptId)
{
	deleteScriptFromMap(scriptId);
	deleteScriptFromDatabase(connection, scriptId);
}

void JSManager::deleteScriptFromMap(const int scriptId)
{
	auto iter = scriptMap.find(scriptId);

	if(iter != scriptMap.end())
	{
		delete (*iter).second;
		scriptMap.erase(iter);
	}
}

void JSManager::deleteScriptFromDatabase(sql::Connection connection, int scriptId)
{
	std::stringstream sqlBuffer;

	sqlBuffer	<< " DELETE FROM script"
				<< " WHERE id = " << scriptId;

	connection->sendRawQuery(sqlBuffer.str());
}

const char *JSManager::getFunctionFilename(const std::string &functionName)
{
	if(!flusspferd::global().has_property(functionName) || !flusspferd::global().get_property(functionName).is_function())
		return nullptr;

	JSContext *context = flusspferd::Impl::get_context(flusspferd::current_context());

	if(context == nullptr)
		return nullptr;

	JS::RootedObject globalObject(context, flusspferd::global().get_object_ptr());
	JS::RootedValue methodValue(context);
	if (!JS_GetProperty(context, globalObject, functionName.c_str(), &methodValue))
		return nullptr;
	JSFunction *function = JS_ValueToFunction(context, methodValue);
	
	if(function == nullptr)
		return nullptr;

	JS::RootedFunction rfunc(context, function);
	JSScript *jsScript = JS_GetFunctionScript(context, rfunc);
	if(jsScript == nullptr)
		return nullptr;

	return JS_GetScriptFilename(jsScript);
}
