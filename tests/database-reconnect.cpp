// Exercises the game's real SetupMySQL() and script monitor loops, extracted
// from src/ by run-database-reconnect.sh, against a fake database that can be
// switched off. The original bug: a reconnect freed the shared sql::Context
// while the file monitor thread was still reading it.
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <list>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#define BRF 0
#define TRUE 1
#define LVL_APPR 0
#define LVL_BUILDER 0

static void check(bool condition, const char *what)
{
	if (!condition)
	{
		std::cerr << "FAIL: " << what << std::endl;
		std::_Exit(1);
	}
}

std::atomic<bool> databaseUp{true};
std::atomic<int> databaseGeneration{0}; // bumped on restart; old connections die
std::atomic<int> monitorConnectAttempts{0}, contextsCreated{0}, importQueries{0}, fileScans{0};
std::atomic<int> outageLogs{0}, reconnectLogs{0};
std::thread::id mainThread;

namespace sql
{
struct Exception
{
	std::string message;
	std::string getMessage() { return message; }
	virtual ~Exception() = default;
	virtual void report() {}
};
struct QueryException : Exception { QueryException() { message = "query failed"; } };
struct ConnectionException : Exception { explicit ConnectionException(std::string m) { message = std::move(m); } };

struct Row {};
struct _Query
{
	bool hasNextRow() { return false; }
	Row getRow() { return {}; }
};
using Query = std::shared_ptr<_Query>;

struct _Connection
{
	int generation = databaseGeneration;
	bool isConnected() { return databaseUp && generation == databaseGeneration; }
	Query sendQuery(const std::string &)
	{
		if (!isConnected()) throw QueryException();
		++importQueries;
		return std::make_shared<_Query>();
	}
	void sendRawQuery(const std::string &) { if (!isConnected()) throw QueryException(); }
};
using Connection = std::shared_ptr<_Connection>;

struct _Context
{
	std::string host, user, password, name;
	Connection createConnection()
	{
		const bool background = std::this_thread::get_id() != mainThread;
		if (background) ++monitorConnectAttempts;
		if (databaseUp) return std::make_shared<_Connection>();
		// Stay inside the failing call, as mysql_real_connect() does, and then
		// build the same message from the context's own strings.
		if (background) std::this_thread::sleep_for(std::chrono::milliseconds(20));
		throw ConnectionException("Failed to connect to '" + name + "' as '" + user + "' @" + host);
	}
};
using Context = std::shared_ptr<_Context>;
Context createContext(const std::string &h, const std::string &u, const std::string &p, const std::string &n)
{
	++contextsCreated;
	return Context(new _Context{h, u, p, n});
}

struct BatchInsertStatement
{
	BatchInsertStatement(Connection, const std::string &, unsigned) {}
	void addField(const std::string &) {}
	void start() {}
	void finish() {}
};
}

struct Game
{
	sql::Context context;
	sql::Connection connection;
	std::string getBasicConfigValue(const std::string &key) { return key + " long enough to be on the heap"; }
	void setContext(sql::Context c) { context = c; }
	void setConnection(sql::Connection c) { connection = c; }
} gameInstance, *game = &gameInstance;

sql::Context dbContext;
sql::Connection gameDatabase;

template<typename... Args> void Log(const char *format, Args...)
{
	const std::string text(format);
	if (text.find("cannot reach the database") != std::string::npos) ++outageLogs;
	if (text.find("reconnected to the database") != std::string::npos) ++reconnectLogs;
}
template<typename... Args> void MudLog(int, int, int, const char *, Args...) {}

struct Text { std::string toString() { return {}; } };
struct Operation { std::string getStandardName() { return {}; } };
struct ScriptImport { unsigned long long id = 0; std::string filePath; Text queuedDatetime; Operation *operation = nullptr; };
ScriptImport *getScriptImport(sql::Row) { return new ScriptImport; }
struct SQLUtil { template<typename I> static std::string buildListSQL(I, I, bool, bool) { return {}; } };

struct JSManager
{
	std::atomic<bool> scriptImportThreadRunning{true}, monitorFileModificationsThreadRunning{true};
	std::mutex scriptImportMutex, monitorFilesystemRunOnceMutex;
	bool monitorFilesystemRunOnce = false;
	std::list<ScriptImport *> queues[2];
	std::list<ScriptImport *> *scriptImportReadQueue = &queues[0], *scriptImportWriteQueue = &queues[1];
	int checkFileModifications(const char *, const char *, sql::BatchInsertStatement &) { ++fileScans; return 0; }
	void monitorScriptImportTable(sql::Connection connection, bool continuous);
	void monitorFileModifications(bool continuous, bool useMainDatabaseConnection);
};

#include "database-reconnect-under-test.inc"

int main()
{
	using namespace std::chrono_literals;
	mainThread = std::this_thread::get_id();
	SetupMySQL(true);
	const auto *originalContext = dbContext.get();
	const auto originalConnection = gameDatabase;

	JSManager manager;
	std::thread imports(&JSManager::monitorScriptImportTable, &manager, dbContext->createConnection(), true);
	std::thread files(&JSManager::monitorFileModifications, &manager, true, false);
	std::this_thread::sleep_for(500ms);
	check(importQueries == 1 && fileScans == 1, "monitors run while the database is up");

	databaseUp = false;
	++databaseGeneration;
	const int attemptsBefore = monitorConnectAttempts;
	// Keep replacing the connection while the monitors fail. Far more often than
	// the game does, so that the old use-after-free is hit every time.
	for (int i = 0; i < 300; ++i)
	{
		SetupMySQL(false);
		check(gameDatabase == originalConnection, "a failed reconnect keeps the old connection");
		std::this_thread::sleep_for(10ms);
	}
	check(monitorConnectAttempts - attemptsBefore <= 2, "failed connections are not retried in a tight loop");

	std::this_thread::sleep_for(4s); // both monitors have now seen the outage
	check(outageLogs == 2, "each monitor reports an outage once");

	databaseUp = true;
	const int queriesBefore = importQueries, scansBefore = fileScans;
	SetupMySQL(false);
	check(gameDatabase != originalConnection && gameDatabase->isConnected(), "the game reconnects");
	check(game->connection == gameDatabase, "the game object gets the new connection");
	std::this_thread::sleep_for(6s);
	check(importQueries > queriesBefore, "the script import monitor recovers");
	check(fileScans > scansBefore, "the script file monitor recovers");
	check(reconnectLogs == 2, "each monitor reports its recovery once");
	check(dbContext.get() == originalContext && contextsCreated == 1, "the shared context is never replaced");

	manager.scriptImportThreadRunning = false;
	manager.monitorFileModificationsThreadRunning = false;
	imports.join();
	files.join();
	std::cout << "PASS: database outage, bounded retries, reconnect and script monitor recovery\n";
}
