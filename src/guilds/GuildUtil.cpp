#include "../conf.h"
#include "../Game.h"
#include "../dbutils/QueryUtil.h"
#include "../dbutils/StoreDataObjectSQLBuilder.h"
#include "../EntityType.h"
#include "../CharacterUtil.h"
#include "../structs.h"
#include "../utils.h"
#include "../comm.h"
#include "../screen.h"
#include "../interpreter.h"
#include "../db.h"
#include "../Descriptor.h"
#include "../rooms/Room.h"

#include "GuildUtil.h"
#include "Guild.h"
#include "GuildApplication.h"
#include "GuildApplicationSignature.h"
#include "UserGuild.h"
#include "GuildJoinApplication.h"
#include "GuildJoinApplicationStatus.h"
#include "GuildRank.h"
#include "GuildRankRole.h"

extern Descriptor *descriptor_list;

GuildUtil *GuildUtil::self = nullptr;

GuildUtil::GuildUtil()
{
	this->coppersToCreateNewGuild = 100000; //10 gold.
	this->maxGuildNameLength = 40;
	this->maxGuildDescriptionLength = 255;
	this->maxDeniedReasonLength = 255;
	this->minimumLevelToSubmitGuildApplication = 30;
	this->numberOfRequiredSignaturesForNewGuild = 3;
	this->minimumLevelToJoinGuild = 30;
}

GuildUtil::~GuildUtil()
{
	MiscUtil::freeMapValues(guildMap);
	MiscUtil::freeMapValues(guildApplicationMap);
	MiscUtil::freeMapValues(userGuildMap);
	MiscUtil::freeMapValues(userIdToUserGuildsMap);
	MiscUtil::freeMapValues(guildIdToUserGuildsMap);
	MiscUtil::freeMapValues(guildApplicationSignatureMap);
	MiscUtil::freeMapValues(userIdToGuildApplicationSignaturesMap);
	MiscUtil::freeMapValues(guildApplicationIdToGuildApplicationSignaturesMap);
	MiscUtil::freeMapValues(guildJoinApplicationMap);
	MiscUtil::freeMapValues(userIdToGuildJoinApplicationsMap);
	MiscUtil::freeMapValues(guildIdToGuildJoinApplicationsMap);
	MiscUtil::freeMapValues(guildRankMap);
	MiscUtil::freeMapValues(guildIdToGuildRanksMap);
	MiscUtil::freeMapValues(guildRankRoleMap);
	MiscUtil::freeMapValues(guildRankIdToGuildRankRolesMap);
}

GuildUtil *GuildUtil::get()
{
	return !GuildUtil::self ? (GuildUtil::self = new GuildUtil()) : GuildUtil::self;
}

void GuildUtil::destroy()
{
	delete self;
	self = nullptr;
}

Guild *GuildUtil::getGuild(const sql::Row row) const
{
	Guild *guild = new Guild();

	guild->setId(row.getInt("id"));
	guild->setName(row.getString("name"));
	guild->setCreatedDatetime(DateTime(row.getTimestamp("created_datetime")));
	guild->setCreatedByUserId(row.getInt("created_by_user_id"));
	guild->setStatus(GuildStatus::getEnumByValue(row.getInt("status")));
	guild->setStatusLastModifiedDatetime(DateTime(row.getTimestamp("status_last_modified_datetime")));
	guild->setRace(row.getInt("race"));
	guild->setDescription(row.getNullableString("description").value_or(""));
	
	return guild;
}

void GuildUtil::putGuild(sql::Connection connection, Guild *guild) const
{
	auto builder = std::unique_ptr<StoreDataObjectSQLBuilder>(new StoreDataObjectSQLBuilder(connection, "guild"));

	builder
		->put("name", guild->getName())
		->put("created_datetime", guild->getCreatedDatetime())
		->put("created_by_user_id", guild->getCreatedByUserId())
		->put("status", guild->getStatus())
		->put("status_last_modified_datetime", guild->getStatusLastModifiedDatetime())
		->put("race", guild->getRace())
		->put("description", guild->getDescription());
	
	builder->execute(*guild);
}

GuildApplication *GuildUtil::getGuildApplication(const sql::Row row) const
{
	GuildApplication *guildApplication = new GuildApplication();

	guildApplication->setId(row.getInt("id"));
	guildApplication->setGuildName(row.getString("guild_name"));
	guildApplication->setGuildDescription(row.getString("guild_description"));
	guildApplication->setSubmittedDatetime(DateTime(row.getTimestamp("submitted_datetime")));
	guildApplication->setSubmittedByUserId(row.getInt("submitted_by_user_id"));
	guildApplication->setSubmittedByUserRace(row.getInt("submitted_by_user_race"));
	guildApplication->setStatus(GuildApplicationStatus::getEnumByValue(row.getInt("status")));
	guildApplication->setCompletedDatetime(QueryUtil::get()->getNullableDateTime(row, "completed_datetime"));
	guildApplication->setReviewerUserId(row.getNullableInt("reviewer_user_id"));
	guildApplication->setDeniedReason(row.getNullableString("denied_reason"));
	guildApplication->setGuildId(row.getNullableInt("guild_id"));
	guildApplication->setCoppersCharged(row.getInt("coppers_charged"));
	
	return guildApplication;
}

void GuildUtil::putGuildApplication(sql::Connection connection, GuildApplication *guildApplication) const
{
	auto builder = std::unique_ptr<StoreDataObjectSQLBuilder>(new StoreDataObjectSQLBuilder(connection, "guildApplication"));

	builder
		->put("guild_name", guildApplication->getGuildName())
		->put("guild_description", guildApplication->getGuildDescription())
		->put("submitted_datetime", guildApplication->getSubmittedDatetime())
		->put("submitted_by_user_id", guildApplication->getSubmittedByUserId())
		->put("submitted_by_user_race", guildApplication->getSubmittedByUserRace())
		->put("status", guildApplication->getStatus())
		->put("completed_datetime", guildApplication->getCompletedDatetime())
		->put("reviewer_user_id", guildApplication->getReviewerUserId())
		->put("denied_reason", guildApplication->getDeniedReason())
		->put("guild_id", guildApplication->getGuildId())
		->put("coppers_charged", guildApplication->getCoppersCharged());

	builder->execute(*guildApplication);
}

std::map<int, Guild *> GuildUtil::getGuildMap(sql::Connection connection)
{
	return QueryUtil::get()->loadDataObjectMapFromDatabase<Guild *, int>(
		connection,
		"guild",
		[=, this](const sql::Row row) -> Guild* { return this->getGuild(row); },
		[](Guild *guild) -> int { return guild->getId(); }
	);
}

void GuildUtil::loadGuildsFromDatabase(sql::Connection connection)
{
	this->guildMap = getGuildMap(connection);
}

std::map<int, Guild *> GuildUtil::getGuildMap()
{
	return guildMap;
}

void GuildUtil::loadGuildApplicationsFromDatabase(sql::Connection connection)
{
	this->guildApplicationMap = QueryUtil::get()->loadDataObjectMapFromDatabase<GuildApplication *, int>(
		connection,
		"guildApplication",
		[=](sql::Row row) { return GuildUtil::get()->getGuildApplication(row); },
		//std::bind(&GuildUtil::getGuildApplication, this, std::placeholders::_1),
		[](GuildApplication *guildApplication) -> int { return guildApplication->getId(); }
	);
}

GuildApplication *GuildUtil::findGuildApplication(const std::function<bool(GuildApplication *)> &predicate) const
{
	auto element = std::find_if(guildApplicationMap.begin(), guildApplicationMap.end(),
		[&](const std::map<int, GuildApplication *>::value_type & itr) -> bool
		{
			return predicate(itr.second);
		}
	);

	return element == guildApplicationMap.end() ? nullptr : element->second;
}

GuildApplication *GuildUtil::submitGuildApplication(sql::Connection connection, int userId, int userRace, const std::string &guildName, const std::string &guildDescription, const int coppersCharged)
{
	GuildApplication *guildApplication = new GuildApplication();

	guildApplication->setSubmittedDatetime(DateTime());
	guildApplication->setGuildDescription(guildDescription);
	guildApplication->setGuildName(guildName);
	guildApplication->setSubmittedByUserId(userId);
	guildApplication->setStatus(GuildApplicationStatus::pending);
	guildApplication->setCoppersCharged(coppersCharged);
	guildApplication->setSubmittedByUserRace(userRace);
	
	putGuildApplication(connection, guildApplication);

	return guildApplicationMap[guildApplication->getId()] = guildApplication;
}

void GuildUtil::denyGuildApplication(sql::Connection connection, int guildApplicationId, int deniedByUserId, const std::string &deniedReason)
{
	GuildApplication *guildApplication = guildApplicationMap[guildApplicationId];

	guildApplication->setCompletedDatetime(DateTime());
	guildApplication->setDeniedReason(deniedReason);
	guildApplication->setReviewerUserId(deniedByUserId);
	guildApplication->setStatus(GuildApplicationStatus::denied);
	
	putGuildApplication(connection, guildApplication);

	refundGuildApplication(connection, guildApplication);

	notifyUser(
		guildApplication->getSubmittedByUserId(),
		std::string("Your application to create the Guild `") + guildApplication->getGuildName() + "` has been denied: " + deniedReason
	);
}

//The applicant takes back an application that is still open.
void GuildUtil::withdrawGuildApplication(sql::Connection connection, int guildApplicationId)
{
	GuildApplication *guildApplication = getGuildApplication(guildApplicationId);

	if(guildApplication == nullptr || guildApplication->getStatus()->getApplicationClosed())
		return;

	guildApplication->setCompletedDatetime(DateTime());
	guildApplication->setStatus(GuildApplicationStatus::withdrawn);

	putGuildApplication(connection, guildApplication);

	refundGuildApplication(connection, guildApplication);
}

//Give back what was charged for an application that did not become a Guild.
void GuildUtil::refundGuildApplication(sql::Connection connection, GuildApplication *guildApplication)
{
	int coppers = guildApplication->getCoppersCharged();
	int userId = guildApplication->getSubmittedByUserId();

	if(coppers <= 0)
		return;

	Character *target = CharacterUtil::getOnlineCharacterById(userId);

	if(target != nullptr)
	{//In the game: the gold is written when the character is next saved.
		target->points.gold += coppers;
	}
	else
	{
		//Not in the game. A character that is loaded but sitting at a menu would
		//overwrite the stored amount when it next saves, so keep it in step too.
		for(Descriptor *d = descriptor_list;d;d = d->next)
		{
			if(d->character && !d->character->IsPurged() && d->character->player.idnum == userId)
				d->character->points.gold += coppers;
		}

		std::stringstream sql;
		sql << "UPDATE users SET gold = gold + " << coppers << " WHERE user_id = " << userId;
		connection->sendRawQuery(sql.str());
	}

	notifyUser(userId, std::string("You have been refunded ") + MiscUtil::toString(coppers) + " coppers for your Guild application.");
}

//True if an active Guild or an open application already uses this name.
bool GuildUtil::isGuildNameTaken(const std::string &guildName) const
{
	for(auto iter : guildMap)
	{
		if(iter.second->getStatus() == GuildStatus::active && !str_cmp(iter.second->getName(), guildName))
			return true;
	}

	for(auto iter : guildApplicationMap)
	{
		if(!iter.second->getStatus()->getApplicationClosed() && !str_cmp(iter.second->getGuildName(), guildName))
			return true;
	}

	return false;
}

//Perform approval for Guild application.
void GuildUtil::approveGuildApplication(sql::Connection connection, int guildApplicationId, int approvedByUserId)
{
	GuildApplication *guildApplication = guildApplicationMap[guildApplicationId];

	guildApplication->setCompletedDatetime(DateTime());
	guildApplication->setReviewerUserId(approvedByUserId);
	guildApplication->setStatus(GuildApplicationStatus::approved);

	putGuildApplication(connection, guildApplication);
}

Guild *GuildUtil::getGuild(int guildId) const
{
	std::map<int, Guild*>::const_iterator iter = guildMap.find(guildId);

	return iter == guildMap.end() ? nullptr : iter->second;

}

//Create and store new Guild from its Application.
Guild *GuildUtil::createGuild(sql::Connection connection, int guildApplicationId)
{
	GuildApplication *guildApplication = guildApplicationMap[guildApplicationId];
	Guild *guild = new Guild();

	guild->setCreatedByUserId(guildApplication->getSubmittedByUserId());
	guild->setCreatedDatetime(guildApplication->getCompletedDatetime().value());
	guild->setName(guildApplication->getGuildName());
	guild->setStatus(GuildStatus::active);
	guild->setStatusLastModifiedDatetime(guildApplication->getCompletedDatetime().value());
	guild->setRace(guildApplication->getSubmittedByUserRace());
	guild->setDescription(guildApplication->getGuildDescription());

	putGuild(connection, guild);

	//Record on the application which Guild it became.
	guildApplication->setGuildId(guild->getId());
	putGuildApplication(connection, guildApplication);

	return guildMap[guild->getId()] = guild;
}

//For a newly created Guild, perform tasks such as adding members who submitted the application.
void GuildUtil::initNewlyCreatedGuild(sql::Connection connection, int guildApplicationId, int guildId)
{
	Guild *guild = guildMap[guildId];

	UserGuild *founderUserGuild = this->addCharacterToGuild(connection, guildId, guild->getCreatedByUserId(), true);

	//The founder starts with a rank holding every privilege. Without it nobody could manage the Guild.
	GuildRank leaderRank;
	std::set<int> leaderPrivilegeIds;

	leaderRank.setGuildId(guildId);
	leaderRank.setName("Leader");
	leaderRank.setCreatedDatetime(DateTime());
	leaderRank.setStatus(GuildRankStatus::active);

	for(auto privilegeIter = GuildPrivilege::getStartIterator();privilegeIter != GuildPrivilege::getEndIterator();++privilegeIter)
		leaderPrivilegeIds.insert((*privilegeIter)->getValue());

	GuildRank *storedLeaderRank = this->saveGuildRank(connection, leaderRank, leaderPrivilegeIds, guild->getCreatedByUserId());

	this->setUserGuildRank(connection, founderUserGuild->getId(), storedLeaderRank->getId());

	//Put all players with approved signatures into the Guild.

	for(auto approvedSignature : this->getGuildApplicationSignaturesByGuildApplicationId(guildApplicationId, {GuildApplicationSignatureStatus::approved}))
	{
		if(!this->getActiveUserGuildsByUserId(approvedSignature->getUserId()).empty())
			continue;//The founder, or somebody who is in a Guild already.

		this->addCharacterToGuild(connection, guildId, approvedSignature->getUserId(), true);
	}
}

GuildApplication *GuildUtil::getGuildApplication(int guildApplicationId) const
{
	auto iter = guildApplicationMap.find(guildApplicationId);

	return iter == guildApplicationMap.end() ? nullptr : iter->second;
}

UserGuild *GuildUtil::getUserGuild(const sql::Row row) const
{
	UserGuild *userGuild = new UserGuild();

	userGuild->setId(row.getInt("id"));
	userGuild->setUserId(row.getInt("user_id"));
	userGuild->setGuildId(row.getInt("guild_id"));
	userGuild->setJoinedDatetime(DateTime(row.getTimestamp("joined_datetime")));
	userGuild->setStatus(UserGuildStatus::getEnumByValue(row.getInt("status")));
	userGuild->setStatusLastModifiedDatetime(DateTime(row.getTimestamp("status_last_modified_datetime")));
	userGuild->setGuildRankId(row.getNullableInt("guild_rank_id"));

	return userGuild;
}

void GuildUtil::putUserGuild(sql::Connection connection, UserGuild *userGuild) const
{
	auto builder = std::unique_ptr<StoreDataObjectSQLBuilder>(new StoreDataObjectSQLBuilder(connection, "userGuild"));

	builder
		->put("user_id", userGuild->getUserId())
		->put("guild_id", userGuild->getGuildId())
		->put("joined_datetime", userGuild->getJoinedDatetime())
		->put("status", userGuild->getStatus())
		->put("status_last_modified_datetime", userGuild->getStatusLastModifiedDatetime())
		->put("guild_rank_id", userGuild->getGuildRankId());

	builder->execute(userGuild);
}

void GuildUtil::loadUserGuildsFromDatabase(sql::Connection connection)
{
	this->userGuildMap = QueryUtil::get()->loadDataObjectMapFromDatabase<UserGuild *, int>(
		connection,
		"userGuild",
		[=, this](const sql::Row row) -> UserGuild* { return this->getUserGuild(row); },
		[](UserGuild *userGuild) -> int { return userGuild->getId(); }
	);

	//Build the User ID to User Guild map.
	for(auto iter : userGuildMap) {
		auto userGuild = iter.second;
		MiscUtil::pushToVectorMap(userIdToUserGuildsMap, userGuild->getUserId(), userGuild);
		MiscUtil::pushToVectorMap(guildIdToUserGuildsMap, userGuild->getGuildId(), userGuild);
	}
}

std::vector<Guild *> GuildUtil::getGuilds(const std::vector<GuildStatus*> &statuses)
{
	std::vector<Guild *> guilds;

	for(auto iter : guildMap)
	{
		if(statuses.empty() || std::find(statuses.begin(), statuses.end(), iter.second->getStatus()) != statuses.end())
			guilds.push_back(iter.second);
	}

	return guilds;
}

std::vector<UserGuild *> GuildUtil::getUserGuildsByUserId(int userId, const std::vector<UserGuildStatus*> userGuildStatuses) const
{
	auto iter = userIdToUserGuildsMap.find(userId);

	if(iter == userIdToUserGuildsMap.end())
		return {};

	std::vector<UserGuild*> userGuildList = *(iter->second);

	if(!userGuildStatuses.empty())
	{
		for(auto userGuildIter = userGuildList.begin();userGuildIter != userGuildList.end();)
		{
			auto userGuild = (*userGuildIter);
			if(std::find(userGuildStatuses.begin(), userGuildStatuses.end(), userGuild->getStatus()) == userGuildStatuses.end())
				userGuildIter = userGuildList.erase(userGuildIter);
			else
				++userGuildIter;
		}
	}

	return userGuildList;
}

std::vector<UserGuild *> GuildUtil::getActiveUserGuildsByUserId(int userId) const
{
	std::vector<UserGuild *> userGuilds;

	for(UserGuild *userGuild : getUserGuildsByUserId(userId))
	{
		if(userGuild->getStatus()->getIsActive())
			userGuilds.push_back(userGuild);
	}

	return userGuilds;
}

std::vector<UserGuild *> GuildUtil::getActiveUserGuildsByGuildId(int guildId) const
{
	auto iter = guildIdToUserGuildsMap.find(guildId);

	if(iter == guildIdToUserGuildsMap.end())
		return {};

	std::vector<UserGuild*> userGuildList = *(iter->second);
	std::vector<UserGuild*> userGuildListFinal;

	for(std::vector<UserGuild*>::const_iterator iter = userGuildList.begin();iter != userGuildList.end();++iter)
	{
		auto userGuild = (*iter);

		if(userGuild->getStatus()->getIsActive())
			userGuildListFinal.push_back(userGuild);
	}

	return userGuildListFinal;
}

UserGuild *GuildUtil::getUserGuild(int userGuildId) const
{
	auto iter = userGuildMap.find(userGuildId);

	return iter == userGuildMap.end() ? nullptr : iter->second;
}

//End a membership with the given status. A Guild left with no members is abandoned.
void GuildUtil::endGuildMembership(sql::Connection connection, int userGuildId, UserGuildStatus *status)
{
	auto userGuild = getUserGuild(userGuildId);

	if(userGuild == nullptr || !userGuild->getStatus()->getIsActive())
		return;

	userGuild->setStatus(status);
	userGuild->setStatusLastModifiedDatetime(DateTime());

	putUserGuild(connection, userGuild);

	Guild *guild = getGuild(userGuild->getGuildId());

	if(guild != nullptr && guild->getStatus() == GuildStatus::active && getActiveUserGuildsByGuildId(guild->getId()).empty())
		abandonGuild(connection, guild->getId());
}

//A member is removed by somebody else.
void GuildUtil::removeUserFromGuild(sql::Connection connection, int userGuildId)
{
	auto userGuild = getUserGuild(userGuildId);

	if(userGuild == nullptr || !userGuild->getStatus()->getIsActive())
		return;

	Guild *guild = getGuild(userGuild->getGuildId());
	int userId = userGuild->getUserId();

	endGuildMembership(connection, userGuildId, UserGuildStatus::removed);

	if(guild != nullptr)
		notifyUser(userId, std::string("You have been removed from the Guild `") + guild->getName() + "`.");
}

//A member leaves of their own accord.
void GuildUtil::leaveGuild(sql::Connection connection, int userGuildId)
{
	endGuildMembership(connection, userGuildId, UserGuildStatus::quit);
}

//Close a Guild: every member is removed and every waiting join application is denied.
void GuildUtil::abandonGuild(sql::Connection connection, int guildId)
{
	Guild *guild = getGuild(guildId);

	if(guild == nullptr || guild->getStatus() != GuildStatus::active)
		return;

	DateTime referenceDatetime;

	guild->setStatus(GuildStatus::abandoned);
	guild->setStatusLastModifiedDatetime(referenceDatetime);

	putGuild(connection, guild);

	for(auto userGuild : getActiveUserGuildsByGuildId(guildId))
	{
		userGuild->setStatus(UserGuildStatus::removed);
		userGuild->setStatusLastModifiedDatetime(referenceDatetime);

		putUserGuild(connection, userGuild);

		notifyUser(userGuild->getUserId(), std::string("The Guild `") + guild->getName() + "` has been disbanded.");
	}

	for(auto application : getGuildJoinApplications(std::optional<int>(), guildId, {GuildJoinApplicationStatus::reviewing}))
	{
		application->setStatus(GuildJoinApplicationStatus::denied);
		application->setStatusLastModifiedDatetime(referenceDatetime);
		application->setMessageFromGuild(std::string("The Guild was disbanded."));

		putGuildJoinApplication(connection, application);

		notifyUser(application->getUserId(), std::string("Your application to join the Guild `") + guild->getName() + "` was closed because the Guild has been disbanded.");
	}
}

void GuildUtil::setGuildDescription(sql::Connection connection, int guildId, const std::string &description)
{
	Guild *guild = getGuild(guildId);

	if(guild == nullptr)
		return;

	guild->setDescription(description);

	putGuild(connection, guild);
}

//The active Guild this player belongs to, if any.
Guild *GuildUtil::getActiveGuildByUserId(int userId) const
{
	for(auto userGuild : getActiveUserGuildsByUserId(userId))
	{
		Guild *guild = getGuild(userGuild->getGuildId());

		if(guild != nullptr && guild->getStatus() == GuildStatus::active)
			return guild;
	}

	return nullptr;
}

//This player's active membership of the given Guild, if any.
UserGuild *GuildUtil::getActiveUserGuild(int guildId, int userId) const
{
	for(auto userGuild : getActiveUserGuildsByUserId(userId))
	{
		if(userGuild->getGuildId() == guildId)
			return userGuild;
	}

	return nullptr;
}

//The rank this player holds in their Guild, if any.
GuildRank *GuildUtil::getActiveGuildRankByUserId(int userId) const
{
	Guild *guild = getActiveGuildByUserId(userId);

	if(guild == nullptr)
		return nullptr;

	UserGuild *userGuild = getActiveUserGuild(guild->getId(), userId);

	if(userGuild == nullptr || !userGuild->getGuildRankId())
		return nullptr;

	GuildRank *guildRank = getGuildRank(userGuild->getGuildRankId().value());

	return guildRank != nullptr && guildRank->getStatus() == GuildRankStatus::active ? guildRank : nullptr;
}

void GuildUtil::setUserGuildRank(sql::Connection connection, int userGuildId, const std::optional<int> &guildRankId)
{
	auto userGuild = getUserGuild(userGuildId);

	if(userGuild == nullptr)
		return;

	userGuild->setGuildRankId(guildRankId);

	putUserGuild(connection, userGuild);
}

//Send a line to a player if they are in the game. Players who are away see the outcome in the Guild menus.
void GuildUtil::notifyUser(int userId, const std::string &message) const
{
	Character *target = CharacterUtil::getOnlineCharacterById(userId);

	if(target == nullptr)
		return;

	target->send("%s%s%s%s\r\n",
		COLOR_BOLD(target, CL_NORMAL),
		COLOR_GREEN(target, CL_NORMAL),
		message.c_str(),
		COLOR_NORMAL(target, CL_NORMAL)
	);
}

//Send a line to every member in the game whose rank carries the given privilege.
void GuildUtil::notifyGuildMembersWithPrivilege(int guildId, GuildPrivilege *guildPrivilege, const std::string &message) const
{
	for(auto userGuild : getActiveUserGuildsByGuildId(guildId))
	{
		if(hasPrivilege(guildId, userGuild->getUserId(), guildPrivilege))
			notifyUser(userGuild->getUserId(), message);
	}
}

UserGuild *GuildUtil::addCharacterToGuild(sql::Connection connection, int guildId, int userId, bool announceToPlayer)
{
	UserGuild *userGuild = new UserGuild();

	userGuild->setGuildId(guildId);
	userGuild->setJoinedDatetime(DateTime());
	userGuild->setStatus(UserGuildStatus::active);
	userGuild->setStatusLastModifiedDatetime(userGuild->getJoinedDatetime());
	userGuild->setUserId(userId);

	Character *ch = game->getSignedInCharacterByUserId(userId);

	if(ch == nullptr || ch->getEntityType() == EntityType::player)
		putUserGuild(connection, userGuild);

	userGuildMap[userGuild->getId()] = userGuild;

	MiscUtil::pushToVectorMap(userIdToUserGuildsMap, userGuild->getUserId(), userGuild);
	MiscUtil::pushToVectorMap(guildIdToUserGuildsMap, userGuild->getGuildId(), userGuild);

	if(announceToPlayer)
	{
		Character *playerAddedToGuild = CharacterUtil::getOnlineCharacterById(userId);
		Guild *guild = guildMap[guildId];

		if(playerAddedToGuild)
		{
			playerAddedToGuild->send("%s%sYou have been added to the Guild `%s`!%s\r\n\r\n",
				COLOR_BOLD(playerAddedToGuild, CL_NORMAL),
				COLOR_GREEN(playerAddedToGuild, CL_NORMAL),
				guild->getName().c_str(),
				COLOR_NORMAL(playerAddedToGuild, CL_NORMAL)
			);
		}
	}

	return userGuild;
}

std::vector<GuildApplication *> GuildUtil::getGuildApplicationsRequiringReview() const
{
	std::vector<GuildApplication *> guildApplications;
	for(auto iter : guildApplicationMap)
	{
		if(iter.second->getStatus()->getRequiresReview())
			guildApplications.push_back(iter.second);
	}

	return guildApplications;
}

std::vector<GuildApplication *> GuildUtil::getGuildApplications(const std::optional<int> &userId, const std::vector<GuildApplicationStatus *> statuses) const
{
	std::vector<GuildApplication *> guildApplications;
	for(auto iter : guildApplicationMap)
	{
		auto application = iter.second;
		if(statuses.empty() || std::find(statuses.begin(), statuses.end(), application->getStatus()) != statuses.end())
		{
			if(!userId || userId.value() == application->getSubmittedByUserId())
				guildApplications.push_back(application);
		}
	}

	return guildApplications;
}

std::vector<GuildApplication *> GuildUtil::getGuildApplicationsSorted() const
{
	auto applications = getGuildApplications();
	std::sort(applications.begin(), applications.end(), [](GuildApplication*a, GuildApplication*b) -> bool { return a->getId() < b->getId(); });
	return applications;
}

GuildApplicationSignature *GuildUtil::getGuildApplicationSignature(const sql::Row row) const
{
	auto signature = new GuildApplicationSignature();

	signature->setId(row.getInt("id"));
	signature->setUserId(row.getInt("user_id"));
	signature->setGuildApplicationId(row.getInt("guild_application_id"));
	signature->setStatus(GuildApplicationSignatureStatus::getEnumByValue(row.getInt("status")));
	signature->setCreatedDatetime(DateTime(row.getTimestamp("created_datetime")));
	signature->setStatusLastModifiedDatetime(DateTime(row.getTimestamp("status_last_modified_datetime")));
	signature->setStatusChangedByUserId(row.getInt("status_changed_by_user_id"));

	return signature;
}

GuildApplicationSignature *GuildUtil::getGuildApplicationSignature(int guildApplicationSignatureId) const
{
	auto iter = guildApplicationSignatureMap.find(guildApplicationSignatureId);

	return iter == guildApplicationSignatureMap.end() ? nullptr : iter->second;
}
void GuildUtil::putGuildApplicationSignature(sql::Connection connection, GuildApplicationSignature *guildApplicationSignature) const
{
	auto builder = std::unique_ptr<StoreDataObjectSQLBuilder>(new StoreDataObjectSQLBuilder(connection, "guildApplicationSignature"));

	builder
		->put("user_id", guildApplicationSignature->getUserId())
		->put("guild_application_id", guildApplicationSignature->getGuildApplicationId())
		->put("status", guildApplicationSignature->getStatus())
		->put("created_datetime", guildApplicationSignature->getCreatedDatetime())
		->put("status_last_modified_datetime", guildApplicationSignature->getStatusLastModifiedDatetime())
		->put("status_changed_by_user_id", guildApplicationSignature->getStatusChangedByUserId());

	builder->execute(*guildApplicationSignature);
}

void GuildUtil::loadGuildApplicationSignaturesFromDatabase(sql::Connection connection)
{
	this->guildApplicationSignatureMap = QueryUtil::get()->loadDataObjectMapFromDatabase<GuildApplicationSignature*, int>(
		connection,
		"guildApplicationSignature",
		[=, this](const sql::Row row) { return this->getGuildApplicationSignature(row); },
		[](GuildApplicationSignature* signature) { return signature->getId(); }
	);

	for(auto iter : this->guildApplicationSignatureMap)
	{
		GuildApplicationSignature *signature = iter.second;

		MiscUtil::pushToVectorMap(userIdToGuildApplicationSignaturesMap, signature->getUserId(), signature);
		MiscUtil::pushToVectorMap(guildApplicationIdToGuildApplicationSignaturesMap, signature->getGuildApplicationId(), signature);
	}
}

std::vector<GuildApplicationSignature*> GuildUtil::getGuildApplicationSignaturesByUserId(const int userId) const
{
	return getGuildApplicationSignaturesByUserId(userId, {});
}

std::vector<GuildApplicationSignature*> GuildUtil::getGuildApplicationSignaturesByUserId(const int userId, std::vector<GuildApplicationSignatureStatus*> statuses) const
{
	std::vector<GuildApplicationSignature*> userSignatures;
	std::vector<GuildApplicationSignature*> signatures;

	auto userSignaturesIter = userIdToGuildApplicationSignaturesMap.find(userId);

	if(userSignaturesIter == userIdToGuildApplicationSignaturesMap.end())
		return {};

	userSignatures = *(userSignaturesIter->second);

	for(auto signature : userSignatures)
	{
		if(statuses.empty() || std::find(statuses.begin(), statuses.end(), signature->getStatus()) != statuses.end())
			signatures.push_back(signature);
	}

	return signatures;
}

std::vector<GuildApplicationSignature*> GuildUtil::getGuildApplicationSignaturesByGuildApplicationId(int guildApplicationId) const
{
	return getGuildApplicationSignaturesByGuildApplicationId(guildApplicationId, {});
}

std::vector<GuildApplicationSignature*> GuildUtil::getGuildApplicationSignaturesByGuildApplicationId(int guildApplicationId, std::vector<GuildApplicationSignatureStatus*> statuses) const
{
	std::vector<GuildApplicationSignature*> applicationSignatures;
	std::vector<GuildApplicationSignature*> signatures;

	auto applicationSignaturesIter = guildApplicationIdToGuildApplicationSignaturesMap.find(guildApplicationId);

	if(applicationSignaturesIter == guildApplicationIdToGuildApplicationSignaturesMap.end())
		return {};

	applicationSignatures = *(applicationSignaturesIter->second);

	for(auto signature : applicationSignatures)
	{
		if(statuses.empty() || std::find(statuses.begin(), statuses.end(), signature->getStatus()) != statuses.end())
			signatures.push_back(signature);
	}

	return signatures;
}

int GuildUtil::getNumberOfValidGuildApplicationSignatures(int guildApplicationId) const
{
	return (int)GuildUtil::get()->getGuildApplicationSignaturesByGuildApplicationId(guildApplicationId, {GuildApplicationSignatureStatus::approved}).size();
}

GuildApplicationSignature *GuildUtil::submitGuildApplicationSignature(sql::Connection connection, int userId, int guildApplicationId)
{
	//Create
	auto signature = new GuildApplicationSignature();

	signature->setUserId(userId);
	signature->setStatusChangedByUserId(userId);
	signature->setCreatedDatetime(DateTime());
	signature->setStatusLastModifiedDatetime(signature->getCreatedDatetime());
	signature->setGuildApplicationId(guildApplicationId);
	signature->setStatus(GuildApplicationSignatureStatus::pending);

	//Store
	putGuildApplicationSignature(connection, signature);

	//Push to internal maps.
	this->guildApplicationSignatureMap[signature->getId()] = signature;

	MiscUtil::pushToVectorMap(this->userIdToGuildApplicationSignaturesMap, userId, signature);
	MiscUtil::pushToVectorMap(this->guildApplicationIdToGuildApplicationSignaturesMap, guildApplicationId, signature);
	
	return signature;
}

void GuildUtil::removeGuildSignatureByUser(sql::Connection connection, int guildApplicationSignatureId)
{
	auto signature = guildApplicationSignatureMap[guildApplicationSignatureId];

	signature->setStatus(GuildApplicationSignatureStatus::removed);
	signature->setStatusLastModifiedDatetime(DateTime());
	signature->setStatusChangedByUserId(signature->getUserId());
	
	putGuildApplicationSignature(connection, signature);
}

void GuildUtil::approveSignature(sql::Connection connection, int guildApplicationSignatureId, int approvedByUserId)
{
	auto signature = getGuildApplicationSignature(guildApplicationSignatureId);
	
	signature->setStatus(GuildApplicationSignatureStatus::approved);
	signature->setStatusChangedByUserId(approvedByUserId);
	signature->setStatusLastModifiedDatetime(DateTime());
	
	putGuildApplicationSignature(connection, signature);
}

void GuildUtil::denyGuildApplicationSignature(sql::Connection connection, int guildApplicationSignatureId, int deniedByUserId)
{
	auto signature = getGuildApplicationSignature(guildApplicationSignatureId);

	signature->setStatus(GuildApplicationSignatureStatus::denied);
	signature->setStatusChangedByUserId(deniedByUserId);
	signature->setStatusLastModifiedDatetime(DateTime());

	putGuildApplicationSignature(connection, signature);
}


//Guild Join Applications.
void GuildUtil::loadGuildJoinApplicationsFromDatabase(sql::Connection connection)
{
	this->guildJoinApplicationMap = QueryUtil::get()->loadDataObjectMapFromDatabase<GuildJoinApplication*,int>(
		connection,
		"guildJoinApplication",
		[=, this](const sql::Row row) -> GuildJoinApplication* { return this->getGuildJoinApplication(row); },
		[](GuildJoinApplication *guildJoinApplication) -> int { return guildJoinApplication->getId(); }
	);

	for(auto iter : guildJoinApplicationMap)
	{
		auto application = iter.second;
		MiscUtil::pushToVectorMap(userIdToGuildJoinApplicationsMap, application->getUserId(), application);
		MiscUtil::pushToVectorMap(guildIdToGuildJoinApplicationsMap, application->getGuildId(), application);
	}
}

GuildJoinApplication *GuildUtil::getGuildJoinApplication(const sql::Row row) const
{
	auto application = new GuildJoinApplication();

	application->setId(row.getInt("id"));
	application->setUserId(row.getInt("user_id"));
	application->setGuildId(row.getInt("guild_id"));
	application->setCreatedDatetime(DateTime(row.getTimestamp("created_datetime")));
	application->setStatus(GuildJoinApplicationStatus::getEnumByValue(row.getInt("status")));
	application->setStatusLastModifiedDatetime(DateTime(row.getTimestamp("status_last_modified_datetime")));
	application->setStatusLastModifiedByUserId(row.getInt("status_last_modified_by_user_id"));
	application->setMessageToGuild(row.getString("message_to_guild"));
	application->setMessageFromGuild(row.getNullableString("message_from_guild"));

	return application;
}

void GuildUtil::putGuildJoinApplication(sql::Connection connection, GuildJoinApplication *guildJoinApplication) const
{
	auto builder = std::shared_ptr<StoreDataObjectSQLBuilder>(new StoreDataObjectSQLBuilder(connection, "guildJoinApplication"));

	builder
		->put("user_id", guildJoinApplication->getUserId())
		->put("guild_id", guildJoinApplication->getGuildId())
		->put("created_datetime", guildJoinApplication->getCreatedDatetime())
		->put("status", guildJoinApplication->getStatus())
		->put("status_last_modified_datetime", guildJoinApplication->getStatusLastModifiedDatetime())
		->put("status_last_modified_by_user_id", guildJoinApplication->getStatusLastModifiedByUserId())
		->put("message_to_guild", guildJoinApplication->getMessageToGuild())
		->put("message_from_guild", guildJoinApplication->getMessageFromGuild());

	builder->execute(*guildJoinApplication);
}

GuildJoinApplication *GuildUtil::getGuildJoinApplication(int guildJoinApplicationId) const
{
	auto iter = guildJoinApplicationMap.find(guildJoinApplicationId);

	return iter == guildJoinApplicationMap.end() ? nullptr : iter->second;
}

std::vector<GuildJoinApplication *> GuildUtil::getGuildJoinApplications(const std::optional<int> &userId, const std::optional<int> &guildId, const std::vector<GuildJoinApplicationStatus *> &statuses)
{
	std::vector<GuildJoinApplication *> candidates;
	std::vector<GuildJoinApplication *> guildJoinApplications;

	if(userId)
	{
		auto iter = userIdToGuildJoinApplicationsMap.find(userId.value());

		if(iter != userIdToGuildJoinApplicationsMap.end() && iter->second != nullptr)
			candidates = *(iter->second);
	}
	else if(guildId)
	{
		auto iter = guildIdToGuildJoinApplicationsMap.find(guildId.value());

		if(iter != guildIdToGuildJoinApplicationsMap.end() && iter->second != nullptr)
			candidates = *(iter->second);
	}
	else
	{
		candidates = MiscUtil::mapValuesToVector(guildJoinApplicationMap);
	}

	for(auto application : candidates)
	{
		if(guildId && application->getGuildId() != guildId.value())
			continue;
		if(!statuses.empty() && std::find(statuses.begin(), statuses.end(), application->getStatus()) == statuses.end())
			continue;

		guildJoinApplications.push_back(application);
	}

	return guildJoinApplications;
}

GuildJoinApplication *GuildUtil::submitGuildJoinApplication(sql::Connection connection, int userId, int guildId, const std::string &messageToGuild)
{
	auto application = new GuildJoinApplication();

	DateTime referenceDatetime;

	application->setCreatedDatetime(referenceDatetime);
	application->setGuildId(guildId);
	application->setMessageToGuild(messageToGuild);
	application->setStatus(GuildJoinApplicationStatus::reviewing);
	application->setStatusLastModifiedByUserId(userId);
	application->setStatusLastModifiedDatetime(referenceDatetime);
	application->setUserId(userId);

	putGuildJoinApplication(connection, application);

	this->guildJoinApplicationMap[application->getId()] = application;

	MiscUtil::pushToVectorMap(this->userIdToGuildJoinApplicationsMap, application->getUserId(), application);
	MiscUtil::pushToVectorMap(this->guildIdToGuildJoinApplicationsMap, application->getGuildId(), application);

	PlayerIndex *applicantPlayerIndex = CharacterUtil::getPlayerIndexByUserId(userId);

	notifyGuildMembersWithPrivilege(
		guildId,
		GuildPrivilege::approveNewGuildMembers,
		(applicantPlayerIndex ? applicantPlayerIndex->name : std::string("Someone")) + " has applied to join your Guild. Use the GUILDS command to review the application."
	);

	return application;
}

//Accept an application: the applicant becomes a member.
void GuildUtil::approveGuildJoinApplication(sql::Connection connection, int guildJoinApplicationId, int reviewedByUserId, const std::optional<std::string> &messageFromGuild)
{
	auto application = getGuildJoinApplication(guildJoinApplicationId);

	if(application == nullptr || application->getStatus() != GuildJoinApplicationStatus::reviewing)
		return;

	application->setStatus(GuildJoinApplicationStatus::approved);
	application->setStatusLastModifiedByUserId(reviewedByUserId);
	application->setStatusLastModifiedDatetime(DateTime());
	application->setMessageFromGuild(messageFromGuild);

	putGuildJoinApplication(connection, application);

	addCharacterToGuild(connection, application->getGuildId(), application->getUserId(), true);

	if(messageFromGuild)
		notifyUser(application->getUserId(), std::string("Message from the Guild: ") + messageFromGuild.value());
}

void GuildUtil::denyGuildJoinApplication(sql::Connection connection, int guildJoinApplicationId, int reviewedByUserId, const std::optional<std::string> &messageFromGuild)
{
	auto application = getGuildJoinApplication(guildJoinApplicationId);

	if(application == nullptr || application->getStatus() != GuildJoinApplicationStatus::reviewing)
		return;

	application->setStatus(GuildJoinApplicationStatus::denied);
	application->setStatusLastModifiedByUserId(reviewedByUserId);
	application->setStatusLastModifiedDatetime(DateTime());
	application->setMessageFromGuild(messageFromGuild);

	putGuildJoinApplication(connection, application);

	Guild *guild = getGuild(application->getGuildId());

	notifyUser(
		application->getUserId(),
		std::string("Your application to join the Guild `") + (guild ? guild->getName() : std::string("<Unknown>")) + "` has been denied."
			+ (messageFromGuild ? std::string(" Message from the Guild: ") + messageFromGuild.value() : std::string())
	);
}

void GuildUtil::removeGuildJoinApplication(sql::Connection connection, int removedByUserId, int guildJoinApplicationId)
{
	auto application = guildJoinApplicationMap[guildJoinApplicationId];

	application->setStatus(GuildJoinApplicationStatus::removed);
	application->setStatusLastModifiedByUserId(removedByUserId);
	application->setStatusLastModifiedDatetime(DateTime());

	putGuildJoinApplication(connection, application);
}

int GuildUtil::getNumberOfActiveGuildMembers(int guildId) const
{
	return (int)getActiveUserGuildsByGuildId(guildId).size();
}

void GuildUtil::guildsCommandHandler(Character *ch, char *argument, int cmd, int subcmd)
{
	game->getGuildEditorInterface()->setupNewInstance(ch);
}

//GTALK: speak to every member of your Guild who is in the game.
void GuildUtil::guildTalkCommandHandler(Character *ch, char *argument, int cmd, int subcmd)
{
	if(ch->IsPurged() || IS_NPC(ch))
		return;

	skip_spaces(&argument);

	Guild *guild = getActiveGuildByUserId(ch->player.idnum);

	if(guild == nullptr)
	{
		ch->send("You are not a member of a Guild.\r\n");
		return;
	}
	if(PLR_FLAGGED(ch, PLR_NOSHOUT))
	{
		ch->send("You cannot talk to your Guild!\r\n");
		return;
	}
	if(ROOM_FLAGGED(ch->in_room, ROOM_SOUNDPROOF))
	{
		ch->send("The walls seem to absorb your words.\r\n");
		return;
	}
	if(!*argument)
	{
		ch->send("What do you want to tell your Guild?\r\n");
		return;
	}

	for(auto userGuild : getActiveUserGuildsByGuildId(guild->getId()))
	{
		Character *member = CharacterUtil::getOnlineCharacterById(userGuild->getUserId());

		if(member == nullptr || member == ch || member->desc == nullptr)
			continue;
		if(AFF_FLAGGED(member, AFF_DEAF) && GET_LEVEL(member) <= LVL_IMMORT)
			continue;

		member->send("%s%s tells the Guild, '%s'%s\r\n",
			COLOR_CYAN(member, CL_NORMAL),
			GET_NAME(ch),
			argument,
			COLOR_NORMAL(member, CL_NORMAL)
		);
	}

	ch->send("%sYou tell the Guild, '%s'%s\r\n", COLOR_CYAN(ch, CL_NORMAL), argument, COLOR_NORMAL(ch, CL_NORMAL));

	CommManager::GetManager().SaveComm("guild", argument, ch, ch->in_room->getVnum());
}

//Guild Ranks
void GuildUtil::loadGuildRanksFromDatabase(sql::Connection connection)
{
	guildRankMap = QueryUtil::get()->loadDataObjectMapFromDatabase<GuildRank*, int>(
		connection,
		"guildRank",
		[=, this](const sql::Row row) -> GuildRank* { return this->getGuildRank(row); },
		[](GuildRank *guildRank) -> int { return guildRank->getId(); }
	);

	for(auto guildRankIter : guildRankMap)
	{
		auto guildRank = guildRankIter.second;

		MiscUtil::pushToVectorMap(guildIdToGuildRanksMap, guildRank->getGuildId(), guildRank);
	}
}

GuildRank *GuildUtil::getGuildRank(const sql::Row row) const
{
	GuildRank *guildRank = new GuildRank();

	guildRank->setId(row.getInt("id"));
	guildRank->setGuildId(row.getInt("guild_id"));
	guildRank->setName(row.getString("name"));
	guildRank->setCreatedDatetime(DateTime(row.getTimestamp("created_datetime")));
	guildRank->setStatus(GuildRankStatus::getEnumByValue(row.getInt("status")));
	guildRank->setStatusLastModifiedDatetime(DateTime(row.getTimestamp("status_last_modified_datetime")));
	guildRank->setStatusLastModifiedByUserId(row.getInt("status_last_modified_by_user_id"));

	return guildRank;
}

void GuildUtil::putGuildRank(sql::Connection connection, GuildRank *guildRank) const
{
	StoreDataObjectSQLBuilder builder(connection, "guildRank");

	builder.  put("guild_id", guildRank->getGuildId())
			->put("name", guildRank->getName())
			->put("created_datetime", guildRank->getCreatedDatetime())
			->put("status", guildRank->getStatus())
			->put("status_last_modified_datetime", guildRank->getStatusLastModifiedDatetime())
			->put("status_last_modified_by_user_id", guildRank->getStatusLastModifiedByUserId());

	builder.execute(guildRank);
}

GuildRank *GuildUtil::getGuildRank(int guildRankId) const
{
	auto iter = guildRankMap.find(guildRankId);

	return iter == guildRankMap.end() ? nullptr : iter->second;
}

std::vector<GuildRank *> GuildUtil::getGuildRanks(const std::optional<int> guildId, const std::vector<GuildRankStatus*> &statuses) const
{
	
	std::vector<GuildRank*> guildRanksCopy;
	std::vector<GuildRank*> guildRanksFinal;

	if(guildId)
	{
		auto guildRanksIter = guildIdToGuildRanksMap.find(guildId.value());
		
		if(guildRanksIter == guildIdToGuildRanksMap.end())
			return {};

		guildRanksCopy = *(guildRanksIter->second);
	}
	else
	{
		guildRanksCopy = MiscUtil::mapValuesToVector(guildRankMap);
	}

	if(statuses.empty())
		return guildRanksCopy;

	for(auto guildRank : guildRanksCopy)
	{
		if(std::find(statuses.begin(), statuses.end(), guildRank->getStatus()) != statuses.end())
			guildRanksFinal.push_back(guildRank);
	}

	return guildRanksFinal;
}

//Remove a rank. Members who held it are left without a rank.
void GuildUtil::removeGuildRank(sql::Connection connection, int userId, int guildRankId)
{
	auto guildRank = getGuildRank(guildRankId);

	if(guildRank == nullptr)
		return;

	guildRank->setStatus(GuildRankStatus::removed);
	guildRank->setStatusLastModifiedByUserId(userId);
	guildRank->setStatusLastModifiedDatetime(DateTime());

	putGuildRank(connection, guildRank);

	for(auto userGuild : getActiveUserGuildsByGuildId(guildRank->getGuildId()))
	{
		if(userGuild->getGuildRankId() && userGuild->getGuildRankId().value() == guildRankId)
			setUserGuildRank(connection, userGuild->getId(), std::optional<int>());
	}
}

void GuildUtil::addGuildRank(sql::Connection connection, GuildRank *guildRank)
{
	putGuildRank(connection, guildRank);

	guildRankMap[guildRank->getId()] = guildRank;
	MiscUtil::pushToVectorMap(guildIdToGuildRanksMap, guildRank->getGuildId(), guildRank);
}

//Store a new rank, or the changes to an existing one, with exactly the given privileges.
//The rank passed in is the caller's own copy; the stored rank is returned.
GuildRank *GuildUtil::saveGuildRank(sql::Connection connection, const GuildRank &editedGuildRank, const std::set<int> &guildPrivilegeIds, int userId)
{
	GuildRank *guildRank;
	DateTime referenceDatetime;

	if(editedGuildRank.isNew())
	{
		guildRank = new GuildRank(editedGuildRank);

		guildRank->setStatus(GuildRankStatus::active);
		guildRank->setStatusLastModifiedByUserId(userId);
		guildRank->setStatusLastModifiedDatetime(referenceDatetime);

		addGuildRank(connection, guildRank);
	}
	else
	{
		guildRank = getGuildRank(editedGuildRank.getId());

		if(guildRank == nullptr)
			return nullptr;

		guildRank->setName(editedGuildRank.getName());
		guildRank->setStatusLastModifiedByUserId(userId);
		guildRank->setStatusLastModifiedDatetime(referenceDatetime);

		putGuildRank(connection, guildRank);
	}

	//NOTE: From here on out, we have a valid guildRank->getId()

	//Now apply any changes to rank roles.
	std::vector<GuildRankRole*> existingGuildRankRolesVector = getGuildRankRoles(guildRank->getId());

	for(auto guildPrivilegeIter = GuildPrivilege::getStartIterator();guildPrivilegeIter != GuildPrivilege::getEndIterator();++guildPrivilegeIter)
	{
		auto privilege = (*guildPrivilegeIter);

		auto existingRoleIter = std::find_if(existingGuildRankRolesVector.begin(), existingGuildRankRolesVector.end(), [=](GuildRankRole *role) {
			return role->getGuildPrivilege() == privilege;
		});

		bool hasRole = existingRoleIter != existingGuildRankRolesVector.end();
		bool wantsRole = guildPrivilegeIds.find(privilege->getValue()) != guildPrivilegeIds.end();

		if(wantsRole && !hasRole)
		{//A role was added.
			auto guildRankRole = new GuildRankRole();

			guildRankRole->setGuildRankId(guildRank->getId());
			guildRankRole->setGuildPrivilege(privilege);

			addGuildRankRole(connection, guildRankRole);
		}
		else if(!wantsRole && hasRole)
		{//A role was removed. It is freed, so drop it from our copy of the list as well.
			removeGuildRankRole(connection, (*existingRoleIter)->getId());
			existingGuildRankRolesVector.erase(existingRoleIter);
		}
	}

	return guildRank;
}

//Guild Rank Roles
void GuildUtil::loadGuildRankRolesFromDatabase(sql::Connection connection)
{
	guildRankRoleMap = QueryUtil::get()->loadDataObjectMapFromDatabase<GuildRankRole*, int>(
		connection,
		"guildRankRole",
		[=, this](const sql::Row row) -> GuildRankRole* { return this->getGuildRankRole(row); },
		[](GuildRankRole *guildRankRole) -> int { return guildRankRole->getId(); }
	);

	for(auto iter : guildRankRoleMap)
	{
		auto guildRankRole = iter.second;
		MiscUtil::pushToVectorMap(guildRankIdToGuildRankRolesMap, guildRankRole->getGuildRankId(), guildRankRole);
	}
}

GuildRankRole *GuildUtil::getGuildRankRole(const sql::Row row) const
{
	auto guildRankRole = new GuildRankRole();

	guildRankRole->setId(row.getInt("id"));
	guildRankRole->setGuildRankId(row.getInt("guild_rank_id"));
	guildRankRole->setGuildPrivilege(GuildPrivilege::getEnumByValue(row.getInt("guild_privilege")));

	return guildRankRole;
}

void GuildUtil::putGuildRankRole(sql::Connection connection, GuildRankRole *guildRankRole) const
{
	StoreDataObjectSQLBuilder builder(connection, "guildRankRole");

	builder  .put("guild_rank_id", guildRankRole->getGuildRankId())
			->put("guild_privilege", guildRankRole->getGuildPrivilege());

	builder.execute(guildRankRole);
}

std::vector<GuildRankRole *> GuildUtil::getGuildRankRoles(std::optional<int> guildRankId) const
{
	if(!guildRankId)
		return MiscUtil::mapValuesToVector(guildRankRoleMap);

	auto guildRankRolesIter = guildRankIdToGuildRankRolesMap.find(guildRankId.value());

	if(guildRankRolesIter == guildRankIdToGuildRankRolesMap.end())
		return {};
	return *(guildRankRolesIter->second);
}

void GuildUtil::addGuildRankRole(sql::Connection connection, GuildRankRole *guildRankRole)
{
	putGuildRankRole(connection, guildRankRole);

	guildRankRoleMap[guildRankRole->getId()] = guildRankRole;
	MiscUtil::pushToVectorMap(guildRankIdToGuildRankRolesMap, guildRankRole->getGuildRankId(), guildRankRole);
}

void GuildUtil::removeGuildRankRole(sql::Connection connection, int guildRankRoleId)
{
	auto iter = guildRankRoleMap.find(guildRankRoleId);

	if(iter != guildRankRoleMap.end())
	{
		auto guildRankRole = (*iter).second;

		std::stringstream sql;
		sql << "DELETE FROM guildRankRole WHERE id = " << guildRankRole->getId();
		connection->sendRawQuery(sql.str());

		MiscUtil::popFromVectorMap(guildRankIdToGuildRankRolesMap, guildRankRole->getGuildRankId(), guildRankRole);
		guildRankRoleMap.erase(iter);

		delete guildRankRole;
	}
}

bool GuildUtil::guildRankHasPrivilege(int guildRankId, GuildPrivilege *guildPrivilege) const
{
	for(auto guildRankRole : getGuildRankRoles(guildRankId))
	{
		if(guildRankRole->getGuildPrivilege() == guildPrivilege)
			return true;
	}

	return false;
}

//True if somebody could still manage the Guild's ranks once the given member and/or rank is left out of the count.
//Used to stop a Guild being left with nobody able to hand out ranks.
bool GuildUtil::hasRankManagerExcluding(int guildId, const std::optional<int> &excludedUserGuildId, const std::optional<int> &excludedGuildRankId) const
{
	for(auto userGuild : getActiveUserGuildsByGuildId(guildId))
	{
		if(excludedUserGuildId && userGuild->getId() == excludedUserGuildId.value())
			continue;
		if(!userGuild->getGuildRankId())
			continue;
		if(excludedGuildRankId && userGuild->getGuildRankId().value() == excludedGuildRankId.value())
			continue;
		if(hasPrivilege(guildId, userGuild->getUserId(), GuildPrivilege::manageRanks))
			return true;
	}

	return false;
}

bool GuildUtil::hasPrivilege(int guildId, int userId, GuildPrivilege *guildPrivilege) const
{
	auto userGuilds = this->getActiveUserGuildsByUserId(userId);

	auto userGuildIter = std::find_if(userGuilds.begin(), userGuilds.end(), [=](UserGuild *userGuild) -> bool { return userGuild->getGuildId() == guildId; });
	if(userGuildIter == userGuilds.end())
		return false;

	auto userGuild = *userGuildIter;

	//Do they even have a rank? If not, we don't have the privilege.
	if(!userGuild->getGuildRankId())
		return false;

	//The rank must still exist and belong to this Guild.
	auto guildRank = getGuildRank(userGuild->getGuildRankId().value());

	if(guildRank == nullptr || guildRank->getStatus() != GuildRankStatus::active || guildRank->getGuildId() != guildId)
		return false;

	return guildRankHasPrivilege(guildRank->getId(), guildPrivilege);
}

int GuildUtil::getCoppersToCreateNewGuild() const
{
	return coppersToCreateNewGuild;
}

int GuildUtil::getMaxGuildNameLength() const
{
	return maxGuildNameLength;
}

int GuildUtil::getMaxGuildDescriptionLength() const
{
	return maxGuildDescriptionLength;
}

int GuildUtil::getMaxDeniedReasonLength() const
{
	return maxDeniedReasonLength;
}

int GuildUtil::getMinimumLevelToSubmitGuildApplication() const
{
	return minimumLevelToSubmitGuildApplication;
}

int GuildUtil::getNumberOfRequiredSignaturesForNewGuild() const
{
	return numberOfRequiredSignaturesForNewGuild;
}

int GuildUtil::getMinimumLevelToJoinGuild() const
{
	return minimumLevelToJoinGuild;
}
