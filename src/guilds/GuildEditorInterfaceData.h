#ifndef GUILD_EDITOR_INTERFACE_DATA_H
#define GUILD_EDITOR_INTERFACE_DATA_H

#include <string>
#include <set>

#include "../editor-interface/EditorInterfaceData.h"
#include "GuildRank.h"

class GuildEditorInterfaceData : public EditorInterfaceData
{
private:
protected:
	std::string newGuildName;
	std::string newGuildDescription;
	std::string applicationDenialReason;
	std::string guildSearchText;
	std::string messageFromGuild;
	int guildApplicationId;
	int guildId;
	int guildJoinApplicationId;
	int userGuildId;

	//The rank being added or edited. This is the editor's own copy; nothing is stored until it is saved.
	GuildRank *guildRank;
	bool guildRankChanged;
public:

	//IDs of the privileges switched on for the rank being edited.
	std::set<int> guildRankPrivilegeIds;

	GuildEditorInterfaceData()
	{
		guildApplicationId = -1;
		guildId = -1;
		guildJoinApplicationId = -1;
		userGuildId = -1;
		guildRank = nullptr;
		guildRankChanged = false;
	}

	~GuildEditorInterfaceData()
	{
		delete guildRank;
	}

	std::string getNewGuildName() const { return newGuildName; }
	void setNewGuildName(const std::string &newGuildName) { this->newGuildName = newGuildName; }

	std::string getNewGuildDescription() const { return newGuildDescription; }
	void setNewGuildDescription(const std::string &newGuildDescription) { this->newGuildDescription = newGuildDescription; }

	int getGuildApplicationId() const { return guildApplicationId; }
	void setGuildApplicationId(int guildApplicationId) { this->guildApplicationId = guildApplicationId; }

	std::string getApplicationDenialReason() const { return applicationDenialReason; };
	void setApplicationDenialReason(const std::string &applicationDenialReason) { this->applicationDenialReason = applicationDenialReason; }

	std::string getGuildSearchText() const { return guildSearchText; }
	void setGuildSearchText(const std::string &guildSearchText) { this->guildSearchText = guildSearchText; }

	std::string getMessageFromGuild() const { return messageFromGuild; }
	void setMessageFromGuild(const std::string &messageFromGuild) { this->messageFromGuild = messageFromGuild; }

	int getGuildId() const { return guildId; }
	void setGuildId(int guildId) { this->guildId = guildId; }

	int getGuildJoinApplicationId() const { return guildJoinApplicationId; }
	void setGuildJoinApplicationId(int guildJoinApplicationId) { this->guildJoinApplicationId = guildJoinApplicationId; }

	int getUserGuildId() const { return userGuildId; }
	void setUserGuildId(int userGuildId) { this->userGuildId = userGuildId; }

	GuildRank *getGuildRank() const { return guildRank; };

	//Takes ownership of the rank, freeing any rank that was being edited before.
	void setGuildRank(GuildRank *guildRank)
	{
		if(this->guildRank != guildRank)
			delete this->guildRank;
		this->guildRank = guildRank;
	}

	bool getGuildRankChanged() const { return guildRankChanged; }
	void setGuildRankChanged(bool guildRankChanged) { this->guildRankChanged = guildRankChanged; }
};

#endif