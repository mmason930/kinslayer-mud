// Drives the real GUILDS menus, as several players at once, against a scratch MySQL database.
// See run-guild-menus.sh for how it is built and what the database must contain.
#include "../src/conf.h"
#include "../src/sysdep.h"
#include "../src/structs.h"
#include "../src/utils.h"
#include "../src/db.h"
#include "../src/comm.h"
#include "../src/screen.h"
#include "../src/interpreter.h"
#include "../src/Game.h"
#include "../src/Descriptor.h"
#include "../src/CharacterUtil.h"
#include "../src/rooms/Room.h"
#include "../src/utils/ThreadedLogFile.h"
#include "../src/ku/kuDescriptor.h"
#include "../src/editor-interface/EditorInterfaceInstance.h"
#include "../src/guilds/GuildUtil.h"
#include "../src/guilds/Guild.h"
#include "../src/guilds/GuildApplication.h"
#include "../src/guilds/GuildApplicationSignature.h"
#include "../src/guilds/GuildJoinApplication.h"
#include "../src/guilds/GuildJoinApplicationStatus.h"
#include "../src/guilds/GuildPrivilege.h"
#include "../src/guilds/GuildRank.h"
#include "../src/guilds/GuildRankRole.h"
#include "../src/guilds/UserGuild.h"

#include <cstdlib>
#include <iostream>

extern Character *character_list;
extern Descriptor *descriptor_list;

static int checksRun = 0;

#define CHECK(condition) \
	do { \
		++checksRun; \
		if(!(condition)) { \
			std::cout << "FAIL " << __FILE__ << ":" << __LINE__ << ": " << #condition << std::endl; \
			exit(1); \
		} \
	} while(0)

class TestDescriptor : public Descriptor
{
protected:
	std::string outputSeen;
public:
	TestDescriptor(Character *ch) : Descriptor()
	{
		descriptor = new kuDescriptor(nullptr);
		host = "127.0.0.1";
		connected = CON_PLAYING;
		character = ch;
		next = nullptr;
	}

	virtual void appendToOutputBuffer(const std::string &str) { outputSeen.append(str); }
	virtual void appendToOutputBuffer(const char *str) { outputSeen.append(str); }

	bool saw(const std::string &pattern) const { return outputSeen.find(pattern) != std::string::npos; }
	void clear() { outputSeen.clear(); }
	std::string getOutputSeen() const { return outputSeen; }
};

struct Player
{
	Character *ch;
	TestDescriptor *d;
	int id;

	bool saw(const std::string &pattern) const { return d->saw(pattern); }
	bool inMenu() const { return ch->editorInterfaceInstance != nullptr; }
};

static int queryInt(const std::string &sqlText)
{
	sql::Query query = gameDatabase->sendQuery(sqlText);

	CHECK(query->hasNextRow());

	return atoi(query->getRow()[0].c_str());
}

static Player makePlayer(int id, const std::string &name, int level, int race, int gold, bool online = true)
{
	Player player;

	player.id = id;
	player.ch = new Character(CharPlayer);
	player.ch->player.idnum = id;
	player.ch->player.name = name;
	player.ch->player.level = level;
	player.ch->player.race = race;
	player.ch->points.gold = gold;
	player.d = new TestDescriptor(player.ch);
	player.ch->desc = player.d;

	if(online)
	{
		player.ch->next = character_list;
		character_list = player.ch;
		player.d->next = descriptor_list;
		descriptor_list = player.d;
	}

	auto playerIndex = new PlayerIndex();
	playerIndex->name = name;
	playerIndex->id = id;
	PlayerTable.push_back(playerIndex);

	gameDatabase->sendRawQuery("INSERT INTO users(user_id, gold) VALUES(" + std::to_string(id) + "," + std::to_string(gold) + ")");

	return player;
}

//Type GUILDS, then each line of input, clearing what the player had seen before.
static void guilds(Player &player, std::initializer_list<std::string> inputs)
{
	char argument[1] = {'\0'};

	player.d->clear();

	if(!player.inMenu())
		GuildUtil::get()->guildsCommandHandler(player.ch, argument, 0, 0);

	for(const std::string &input : inputs)
	{
		CHECK(player.inMenu());
		player.ch->editorInterfaceInstance->parse(input);
	}
}

//Leave the menus, however deep the player is.
static void leaveMenus(Player &player)
{
	for(int attempt = 0;attempt < 12 && player.inMenu();++attempt)
	{
		player.d->clear();
		player.ch->editorInterfaceInstance->parse(std::string("q"));

		//Quitting a rank with unsaved changes asks whether to save them.
		if(player.inMenu() && player.saw("(Y/N)"))
			player.ch->editorInterfaceInstance->parse(std::string("n"));
	}

	if(player.inMenu())
		std::cout << GET_NAME(player.ch) << " could not leave the menus. Last output:\n" << player.d->getOutputSeen() << std::endl;

	CHECK(!player.inMenu());
}

static std::string id(char prefix, int value)
{
	return std::string(1, prefix) + std::to_string(value);
}

static void reloadGuildsFromDatabase()
{
	GuildUtil::destroy();//Forget everything held in memory, as a reboot would.

	auto util = GuildUtil::get();

	util->loadGuildsFromDatabase(gameDatabase);
	util->loadGuildApplicationsFromDatabase(gameDatabase);
	util->loadGuildApplicationSignaturesFromDatabase(gameDatabase);
	util->loadUserGuildsFromDatabase(gameDatabase);
	util->loadGuildJoinApplicationsFromDatabase(gameDatabase);
	util->loadGuildRanksFromDatabase(gameDatabase);
	util->loadGuildRankRolesFromDatabase(gameDatabase);
}

int main()
{
	const char *host = getenv("GUILD_TEST_DB_HOST"), *user = getenv("GUILD_TEST_DB_USER");
	const char *password = getenv("GUILD_TEST_DB_PASSWORD"), *database = getenv("GUILD_TEST_DB_NAME");

	if(!host || !user || !password || !database)
	{
		std::cout << "Set GUILD_TEST_DB_HOST, GUILD_TEST_DB_USER, GUILD_TEST_DB_PASSWORD and GUILD_TEST_DB_NAME." << std::endl;
		return 2;
	}

	logfile = fopen("/dev/null", "w");
	mudLog = new ThreadedLogFile(std::string("/dev/null"));
	game = new Game();
	dbContext = sql::createContext(host, user, password, database);
	gameDatabase = dbContext->createConnection();
	game->setContext(dbContext);
	game->setConnection(gameDatabase);
	game->setupEditorInterfaces();

	for(const char *table : {"guild", "guildApplication", "guildApplicationSignature", "userGuild", "guildJoinApplication", "guildRank", "guildRankRole", "users", "comm"})
		gameDatabase->sendRawQuery(std::string("DELETE FROM `") + table + "`");

	auto util = GuildUtil::get();
	const int cost = util->getCoppersToCreateNewGuild();
	const int human = 0, otherRace = 1;

	Player founder = makePlayer(1, "Founder", 30, human, cost);
	Player signerOne = makePlayer(2, "Signerone", 30, human, 0);
	Player signerTwo = makePlayer(3, "Signertwo", 30, human, 0);
	Player signerThree = makePlayer(4, "Signerthree", 30, human, 0);
	Player joiner = makePlayer(5, "Joiner", 30, human, cost);
	Player outsider = makePlayer(6, "Outsider", 30, otherRace, cost);
	Player staff = makePlayer(7, "Staff", LVL_GOD, human, 0);
	SET_BIT_AR(PRF_FLAGS(staff.ch), PRF_LOG1);//Staff see the game's log lines only with their log level turned up.
	SET_BIT_AR(PRF_FLAGS(staff.ch), PRF_LOG2);
	Player lowbie = makePlayer(8, "Lowbie", 10, human, 0);
	Player denied = makePlayer(9, "Denied", 30, human, 0);
	Player rejected = makePlayer(11, "Rejected", 30, human, 0);
	Player loner = makePlayer(12, "Loner", 30, human, cost);
	Player away = makePlayer(13, "Away", 30, human, 0, false);

	//==== Creating an application. A name that is too long must be refused, not stored.
	guilds(founder, {"c", "c", "n", std::string(41, 'x')});
	CHECK(founder.saw("The guild name must be between 1 and 40 characters."));
	guilds(founder, {"Iron Ring", "d", "Smiths of the north", "s"});
	CHECK(founder.saw("An application for the Guild `Iron Ring` has been submitted!"));
	CHECK(founder.ch->points.gold == 0);
	leaveMenus(founder);

	auto application = util->getGuildApplications(founder.id).back();
	const int applicationId = application->getId();
	CHECK(application->getStatus() == GuildApplicationStatus::pending);
	CHECK(queryInt("SELECT COUNT(*) FROM guildApplication WHERE guild_name='Iron Ring' AND status=0 AND coppers_charged=" + std::to_string(cost)) == 1);

	//==== A second application may not reuse the name, whatever its capitalisation.
	guilds(joiner, {"c", "c", "n", "IRON ring", "d", "Copycats", "s"});
	CHECK(joiner.saw("There is already a Guild, or an open application for a Guild, with that name."));
	CHECK(joiner.ch->points.gold == cost);

	//==== Withdrawing an application refunds it, and the applicant can still see it afterwards.
	guilds(joiner, {"n", "Short Lived", "s"});
	CHECK(joiner.ch->points.gold == 0);
	const int withdrawnApplicationId = util->getGuildApplications(joiner.id).back()->getId();
	guilds(joiner, {std::to_string(withdrawnApplicationId), "w", "y"});
	CHECK(joiner.saw("You have withdrawn your application for the Guild `Short Lived`."));
	CHECK(joiner.ch->points.gold == cost);
	CHECK(queryInt("SELECT status FROM guildApplication WHERE id=" + std::to_string(withdrawnApplicationId)) == GuildApplicationStatus::withdrawn->getValue());
	guilds(joiner, {"q"});//Back to the list of applications.
	CHECK(joiner.saw("Your earlier applications:"));
	CHECK(joiner.saw("Withdrawn"));
	leaveMenus(joiner);

	//==== Signing. Too low a level and the wrong race are refused.
	guilds(lowbie, {"c", std::to_string(applicationId), "s"});
	CHECK(lowbie.saw("You must be at least level 30 to sign a Guild Application."));
	leaveMenus(lowbie);
	guilds(outsider, {"c", std::to_string(applicationId), "s"});
	CHECK(outsider.saw("You are not of the same race as the creator of this application."));
	leaveMenus(outsider);

	for(Player *signer : {&signerOne, &signerTwo, &signerThree, &denied})
	{
		guilds(*signer, {"c", std::to_string(applicationId), "s"});
		CHECK(signer->saw("You have signed your support for the creation of the Guild `Iron Ring`."));
		leaveMenus(*signer);
	}
	CHECK(founder.saw("has signed your application for the Guild `Iron Ring`"));

	auto signatureOf = [&](Player &player) -> GuildApplicationSignature*
	{
		auto signatures = util->getGuildApplicationSignaturesByUserId(player.id);
		CHECK(signatures.size() == 1);
		return signatures.front();
	};

	//==== The founder denies one signature (this menu could not be opened before) and approves three.
	guilds(founder, {"c", std::to_string(applicationId), "y"});
	CHECK(founder.saw("Enter the ID of the signature you wish to deny"));
	guilds(founder, {std::to_string(signatureOf(denied)->getId())});
	CHECK(signatureOf(denied)->getStatus() == GuildApplicationSignatureStatus::denied);

	guilds(founder, {"p", std::to_string(signatureOf(signerOne)->getId()), "p", std::to_string(signatureOf(signerTwo)->getId())});
	CHECK(application->getStatus() == GuildApplicationStatus::pending);
	guilds(founder, {"p", std::to_string(signatureOf(signerThree)->getId())});
	CHECK(founder.saw("It will now be reviewed by a staff member."));
	CHECK(application->getStatus() == GuildApplicationStatus::reviewing);
	CHECK(staff.saw("is awaiting review"));//Staff are told that an application is waiting.
	leaveMenus(founder);

	//==== A player may not approve an application; staff can.
	guilds(founder, {"c", std::to_string(applicationId), "a"});
	CHECK(founder.saw("You must be level 103 or greater to perform this operation."));
	leaveMenus(founder);

	guilds(staff, {"c", std::to_string(applicationId), "a", "y"});
	CHECK(staff.saw("The Guild `Iron Ring` has been approved."));
	leaveMenus(staff);

	Guild *guild = util->getActiveGuildByUserId(founder.id);
	CHECK(guild != nullptr);
	const int guildId = guild->getId();
	const std::string guildIdText = std::to_string(guildId);
	CHECK(guild->getDescription() == "Smiths of the north");
	CHECK(application->getGuildId() && application->getGuildId().value() == guildId);
	CHECK(queryInt("SELECT COUNT(*) FROM guild WHERE id=" + guildIdText + " AND description='Smiths of the north' AND status=0") == 1);
	CHECK(queryInt("SELECT guild_id FROM guildApplication WHERE id=" + std::to_string(applicationId)) == guildId);
	CHECK(util->getNumberOfActiveGuildMembers(guildId) == 4);
	CHECK(util->getActiveGuildByUserId(denied.id) == nullptr);
	CHECK(signerOne.saw("You have been added to the Guild `Iron Ring`!"));

	//The founder holds a Leader rank carrying every privilege.
	GuildRank *leaderRank = util->getActiveGuildRankByUserId(founder.id);
	CHECK(leaderRank != nullptr && leaderRank->getName() == "Leader");
	const int leaderRankId = leaderRank->getId();
	CHECK(queryInt("SELECT COUNT(*) FROM guildRankRole WHERE guild_rank_id=" + std::to_string(leaderRankId)) == 4);
	for(auto privilege : {GuildPrivilege::approveNewGuildMembers, GuildPrivilege::removeGuildMembers, GuildPrivilege::manageRanks, GuildPrivilege::manageGuild})
	{
		CHECK(util->hasPrivilege(guildId, founder.id, privilege));
		CHECK(!util->hasPrivilege(guildId, signerOne.id, privilege));
	}

	//==== Joining. Another race cannot even open the Guild; search narrows the list.
	guilds(outsider, {"j", id('G', guildId)});
	CHECK(outsider.saw("Invalid option."));
	leaveMenus(outsider);

	guilds(joiner, {"s", "zzz"});
	CHECK(joiner.saw("have `zzz` in their name"));
	CHECK(!joiner.saw("Iron Ring"));
	guilds(joiner, {"s", "iron"});
	CHECK(joiner.saw("Iron Ring"));
	guilds(joiner, {id('G', guildId)});
	CHECK(joiner.saw("Smiths of the north"));
	guilds(joiner, {"a", "Let me in"});
	CHECK(joiner.saw("You have successfully applied for the Guild `Iron Ring`!"));
	leaveMenus(joiner);
	CHECK(founder.saw("Joiner has applied to join your Guild."));
	CHECK(!signerOne.saw("Joiner has applied to join your Guild."));

	auto joinApplication = util->getGuildJoinApplications(joiner.id, guildId).back();

	//A member without the privilege cannot review it.
	guilds(signerOne, {"m", id('A', joinApplication->getId())});
	CHECK(signerOne.saw("You do not have the privilege to review applications to this Guild."));
	leaveMenus(signerOne);

	//==== The founder approves it, with a message.
	guilds(founder, {"m"});
	CHECK(founder.saw("Viewing Your Guild: "));
	CHECK(founder.saw("Iron Ring"));
	CHECK(founder.saw("Let me in"));
	guilds(founder, {id('A', joinApplication->getId()), "m", "Welcome aboard", "a"});
	CHECK(founder.saw("Joiner is now a member of the Guild."));
	leaveMenus(founder);
	CHECK(joiner.saw("You have been added to the Guild `Iron Ring`!"));
	CHECK(joiner.saw("Message from the Guild: Welcome aboard"));
	CHECK(util->getActiveGuildByUserId(joiner.id) == guild);
	CHECK(queryInt("SELECT COUNT(*) FROM guildJoinApplication WHERE id=" + std::to_string(joinApplication->getId()) + " AND status=1 AND message_from_guild='Welcome aboard' AND status_last_modified_by_user_id=1") == 1);
	CHECK(util->getNumberOfActiveGuildMembers(guildId) == 5);

	//==== And denies another.
	guilds(rejected, {"j", id('G', guildId), "a", "Please"});
	leaveMenus(rejected);
	auto rejectedApplication = util->getGuildJoinApplications(rejected.id, guildId).back();
	guilds(founder, {"m", id('A', rejectedApplication->getId()), "d"});
	CHECK(founder.saw("The application has been denied."));
	leaveMenus(founder);
	CHECK(rejected.saw("Your application to join the Guild `Iron Ring` has been denied."));
	CHECK(util->getActiveGuildByUserId(rejected.id) == nullptr);
	CHECK(queryInt("SELECT status FROM guildJoinApplication WHERE id=" + std::to_string(rejectedApplication->getId())) == GuildJoinApplicationStatus::denied->getValue());

	//==== Ranks. A new rank needs a name; privileges are toggled by ID.
	guilds(founder, {"m", "r", "0", "1", "s"});
	CHECK(founder.saw("You must first give the rank a name."));
	guilds(founder, {"n", "Leader", "s"});
	CHECK(founder.saw("Your Guild already has a rank with that name."));
	guilds(founder, {"n", "Officer", "s"});
	CHECK(founder.saw("The rank `Officer` has been saved."));
	leaveMenus(founder);

	const int officerRankId = queryInt("SELECT id FROM guildRank WHERE guild_id=" + guildIdText + " AND name='Officer' AND status=0");
	const std::string officerRankIdText = std::to_string(officerRankId);
	CHECK(queryInt("SELECT COUNT(*) FROM guildRankRole WHERE guild_rank_id=" + officerRankIdText) == 2);
	CHECK(queryInt("SELECT COUNT(*) FROM guildRankRole WHERE guild_rank_id=" + officerRankIdText + " AND guild_privilege IN (0,1)") == 2);
	CHECK(util->getGuildRanks(guildId, {GuildRankStatus::active}).size() == 2);

	//Editing: take a privilege away, leave with Q and confirm the save.
	guilds(founder, {"m", id('R', officerRankId)});
	CHECK(founder.saw("Edit Guild Rank"));
	guilds(founder, {"1", "q", "y"});
	CHECK(founder.saw("The rank `Officer` has been saved."));
	CHECK(queryInt("SELECT COUNT(*) FROM guildRankRole WHERE guild_rank_id=" + officerRankIdText) == 1);
	CHECK(util->guildRankHasPrivilege(officerRankId, GuildPrivilege::approveNewGuildMembers));
	CHECK(!util->guildRankHasPrivilege(officerRankId, GuildPrivilege::removeGuildMembers));

	//Editing and answering N keeps nothing.
	guilds(founder, {id('R', officerRankId), "2", "q", "n"});
	CHECK(!util->guildRankHasPrivilege(officerRankId, GuildPrivilege::manageRanks));
	leaveMenus(founder);

	//==== Giving a member a rank.
	const int signerOneUserGuildId = util->getActiveUserGuild(guildId, signerOne.id)->getId();
	const int founderUserGuildId = util->getActiveUserGuild(guildId, founder.id)->getId();

	guilds(founder, {"m", id('U', signerOneUserGuildId), id('R', officerRankId)});
	CHECK(founder.saw("The member's rank has been changed."));
	leaveMenus(founder);
	CHECK(signerOne.saw("Your rank in the Guild `Iron Ring` is now `Officer`."));
	CHECK(queryInt("SELECT guild_rank_id FROM userGuild WHERE id=" + std::to_string(signerOneUserGuildId)) == officerRankId);
	CHECK(util->hasPrivilege(guildId, signerOne.id, GuildPrivilege::approveNewGuildMembers));
	CHECK(!util->hasPrivilege(guildId, signerOne.id, GuildPrivilege::manageRanks));

	//The officer still cannot manage ranks, remove members or disband.
	guilds(signerOne, {"m", "r"});
	CHECK(signerOne.saw("You do not have the privilege to manage the ranks of this Guild."));
	guilds(signerOne, {id('U', founderUserGuildId), "k"});
	CHECK(signerOne.saw("You do not have the privilege to remove members from this Guild."));
	guilds(signerOne, {"q", "d"});
	CHECK(signerOne.saw("You do not have the privilege to disband this Guild."));
	leaveMenus(signerOne);

	//==== The Guild can never be left with nobody able to manage ranks.
	guilds(founder, {"m", "l"});
	CHECK(founder.saw("You are the only member able to manage ranks."));
	guilds(founder, {id('U', founderUserGuildId), "n"});
	CHECK(founder.saw("nobody else in the Guild would be able to manage ranks"));
	guilds(founder, {"k"});
	CHECK(founder.saw("You cannot remove yourself."));
	guilds(founder, {"q", id('R', leaderRankId), "2", "s"});
	CHECK(founder.saw("You cannot take `Manage Ranks` away from this rank"));
	guilds(founder, {"d", "y"});
	CHECK(founder.saw("You cannot delete this rank"));
	leaveMenus(founder);
	CHECK(util->hasPrivilege(guildId, founder.id, GuildPrivilege::manageRanks));
	CHECK(queryInt("SELECT status FROM guildRank WHERE id=" + std::to_string(leaderRankId)) == 0);

	//==== Everything above must survive a reboot: reload every table and look again.
	reloadGuildsFromDatabase();
	util = GuildUtil::get();
	guild = util->getGuild(guildId);
	CHECK(guild != nullptr && guild->getDescription() == "Smiths of the north");
	CHECK(util->getNumberOfActiveGuildMembers(guildId) == 5);
	CHECK(util->getGuildRanks(guildId, {GuildRankStatus::active}).size() == 2);
	CHECK(util->getGuildRankRoles(leaderRankId).size() == 4);
	CHECK(util->getGuildRankRoles(officerRankId).size() == 1);
	CHECK(util->hasPrivilege(guildId, founder.id, GuildPrivilege::manageGuild));
	CHECK(util->hasPrivilege(guildId, signerOne.id, GuildPrivilege::approveNewGuildMembers));
	CHECK(!util->hasPrivilege(guildId, signerTwo.id, GuildPrivilege::approveNewGuildMembers));
	CHECK(util->getActiveGuildRankByUserId(signerOne.id)->getName() == "Officer");

	//==== Deleting a rank leaves its holders without one.
	guilds(founder, {"m", id('R', officerRankId), "d", "y"});
	CHECK(founder.saw("The rank `Officer` has been deleted."));
	CHECK(founder.saw("Viewing Your Guild: "));//Back at the Guild, not in a menu for a rank that is gone.
	leaveMenus(founder);
	CHECK(queryInt("SELECT status FROM guildRank WHERE id=" + officerRankIdText) == 1);
	CHECK(queryInt("SELECT COUNT(*) FROM userGuild WHERE id=" + std::to_string(signerOneUserGuildId) + " AND guild_rank_id IS NULL") == 1);
	CHECK(util->getActiveGuildRankByUserId(signerOne.id) == nullptr);
	CHECK(!util->hasPrivilege(guildId, signerOne.id, GuildPrivilege::approveNewGuildMembers));

	//==== Removing a member, while that member is looking at the Guild.
	const int signerTwoUserGuildId = util->getActiveUserGuild(guildId, signerTwo.id)->getId();
	guilds(signerTwo, {"m"});
	guilds(founder, {"m", id('U', signerTwoUserGuildId), "k", "y"});
	CHECK(founder.saw("Signertwo has been removed from the Guild."));
	CHECK(founder.saw("That player is no longer a member of the Guild."));
	leaveMenus(founder);
	CHECK(signerTwo.saw("You have been removed from the Guild `Iron Ring`."));
	CHECK(queryInt("SELECT status FROM userGuild WHERE id=" + std::to_string(signerTwoUserGuildId)) == 1);
	CHECK(util->getNumberOfActiveGuildMembers(guildId) == 4);
	guilds(signerTwo, {"r"});//The removed player's open menu must close itself, not act on the Guild.
	CHECK(signerTwo.saw("That Guild is no longer available to you."));
	leaveMenus(signerTwo);
	guilds(signerTwo, {"m"});
	CHECK(signerTwo.saw("You must first join a Guild!"));
	leaveMenus(signerTwo);

	//==== Leaving.
	const int signerThreeUserGuildId = util->getActiveUserGuild(guildId, signerThree.id)->getId();
	guilds(signerThree, {"m", "l", "n"});
	CHECK(util->getActiveGuildByUserId(signerThree.id) == guild);
	guilds(signerThree, {"l", "y"});
	CHECK(signerThree.saw("You have left the Guild `Iron Ring`."));
	CHECK(signerThree.inMenu());
	leaveMenus(signerThree);
	CHECK(queryInt("SELECT status FROM userGuild WHERE id=" + std::to_string(signerThreeUserGuildId)) == 2);
	CHECK(util->getNumberOfActiveGuildMembers(guildId) == 3);

	//==== Description.
	guilds(founder, {"m", "e", "Smiths and miners"});
	CHECK(founder.saw("Smiths and miners"));
	leaveMenus(founder);
	CHECK(queryInt("SELECT COUNT(*) FROM guild WHERE id=" + guildIdText + " AND description='Smiths and miners'") == 1);

	//==== The Guild channel reaches members in the game, and nobody else.
	Room *room = new Room();//Never freed: destroying a Room starts the script engine, which this test does not set up.
	char speech[] = "  hammer time";
	for(Player *player : {&founder, &signerOne, &joiner, &signerTwo, &outsider})
	{
		player->ch->in_room = room;
		player->d->clear();
	}
	util->guildTalkCommandHandler(founder.ch, speech, 0, 0);
	CHECK(founder.saw("You tell the Guild, 'hammer time'"));
	CHECK(signerOne.saw("Founder tells the Guild, 'hammer time'"));
	CHECK(joiner.saw("Founder tells the Guild, 'hammer time'"));
	CHECK(!signerTwo.saw("hammer time"));
	CHECK(!outsider.saw("hammer time"));
	CHECK(queryInt("SELECT COUNT(*) FROM comm WHERE type='guild' AND message='hammer time' AND sender_id=1") == 1);
	util->guildTalkCommandHandler(outsider.ch, speech, 0, 0);
	CHECK(outsider.saw("You are not a member of a Guild."));

	//==== A denied application is refunded. The applicant here is not in the game, so the stored gold is raised.
	auto awayApplication = util->submitGuildApplication(gameDatabase, away.id, human, "Away Team", "Gone fishing", cost);
	util->denyGuildApplication(gameDatabase, awayApplication->getId(), staff.id, "Not this time");
	CHECK(queryInt("SELECT gold FROM users WHERE user_id=13") == cost);
	CHECK(queryInt("SELECT COUNT(*) FROM guildApplication WHERE id=" + std::to_string(awayApplication->getId()) + " AND status=3 AND denied_reason='Not this time' AND reviewer_user_id=7") == 1);

	//==== Staff deny an application from the menu, with a reason. The applicant is in the game: told why, and refunded.
	auto deniedApplication = util->submitGuildApplication(gameDatabase, denied.id, human, "Doomed", "Will not pass", cost);
	for(Player *signer : {&rejected, &lowbie, &away})
	{
		auto signature = util->submitGuildApplicationSignature(gameDatabase, signer->id, deniedApplication->getId());
		util->approveSignature(gameDatabase, signature->getId(), denied.id);
	}
	deniedApplication->setStatus(GuildApplicationStatus::reviewing);
	util->putGuildApplication(gameDatabase, deniedApplication);
	denied.d->clear();
	guilds(staff, {"c", std::to_string(deniedApplication->getId()), "d", "s"});
	CHECK(staff.saw("You must first enter a denial reason."));
	guilds(staff, {"r", "No smiths", "s"});
	CHECK(staff.saw("The application has been denied."));
	leaveMenus(staff);
	CHECK(denied.saw("Your application to create the Guild `Doomed` has been denied: No smiths"));
	CHECK(denied.saw("You have been refunded"));
	CHECK(denied.ch->points.gold == cost);
	CHECK(queryInt("SELECT COUNT(*) FROM guildApplication WHERE id=" + std::to_string(deniedApplication->getId()) + " AND status=3 AND denied_reason='No smiths' AND reviewer_user_id=7") == 1);
	guilds(denied, {"c"});//The applicant can still find the application, and the reason, afterwards.
	CHECK(denied.saw("Your earlier applications:"));
	CHECK(denied.saw("No smiths"));
	leaveMenus(denied);

	//==== The last member leaving closes the Guild.
	auto lonerApplication = util->submitGuildApplication(gameDatabase, loner.id, human, "Lone Wolves", "Just me", cost);
	util->approveGuildApplication(gameDatabase, lonerApplication->getId(), staff.id);
	Guild *lonerGuild = util->createGuild(gameDatabase, lonerApplication->getId());
	util->initNewlyCreatedGuild(gameDatabase, lonerApplication->getId(), lonerGuild->getId());
	guilds(loner, {"m", "l"});
	CHECK(loner.saw("You are the last member of this Guild: leaving will disband it."));
	guilds(loner, {"y"});
	leaveMenus(loner);
	CHECK(queryInt("SELECT status FROM guild WHERE id=" + std::to_string(lonerGuild->getId())) == 1);
	CHECK(util->getActiveGuildByUserId(loner.id) == nullptr);

	//==== Staff can open any Guild and disband it; a waiting join application is closed with it.
	guilds(rejected, {"j", id('G', guildId), "a", "Second try"});
	leaveMenus(rejected);
	CHECK(util->getGuildJoinApplications(std::optional<int>(), guildId, {GuildJoinApplicationStatus::reviewing}).size() == 1);

	guilds(founder, {"a"});
	CHECK(founder.saw("Invalid option."));//Players have no Administer option.
	leaveMenus(founder);

	guilds(staff, {"a"});
	CHECK(staff.saw("Administer Guilds"));
	CHECK(staff.saw("Iron Ring"));
	CHECK(!staff.saw("Lone Wolves"));
	guilds(staff, {id('G', guildId)});
	CHECK(staff.saw("Viewing the Guild: "));
	guilds(staff, {"d", "y"});
	CHECK(staff.saw("The Guild `Iron Ring` has been disbanded."));
	leaveMenus(staff);
	CHECK(founder.saw("The Guild `Iron Ring` has been disbanded."));
	CHECK(rejected.saw("was closed because the Guild has been disbanded"));
	CHECK(queryInt("SELECT status FROM guild WHERE id=" + guildIdText) == 1);
	CHECK(queryInt("SELECT COUNT(*) FROM userGuild WHERE guild_id=" + guildIdText + " AND status=0") == 0);
	CHECK(queryInt("SELECT COUNT(*) FROM guildJoinApplication WHERE guild_id=" + guildIdText + " AND status=0") == 0);
	CHECK(util->getActiveGuildByUserId(founder.id) == nullptr);
	CHECK(util->getGuilds({GuildStatus::active}).empty());

	//The name is free again once the Guild is gone.
	CHECK(!util->isGuildNameTaken("iron ring"));

	std::cout << "PASS: " << checksRun << " checks across guild creation, signatures, refunds, joining, ranks, privileges, removal, leaving, the guild channel, reload from the database and disbanding" << std::endl;

	return 0;
}
