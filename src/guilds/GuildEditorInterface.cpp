
#include "../structs.h"
#include "../olc/olc.h"
#include "../CharacterUtil.h"
#include "../db.h"
#include "../StringUtil.h"
#include "../TextTableBuilder.h"

#include "GuildEditorInterface.h"
#include "GuildUtil.h"
#include "GuildApplication.h"
#include "Guild.h"
#include "GuildApplicationSignature.h"
#include "GuildJoinApplication.h"
#include "GuildJoinApplicationStatus.h"
#include "UserGuild.h"
#include "GuildRank.h"
#include "GuildRankRole.h"
#include "GuildPrivilege.h"

namespace
{
	//Staff at or above this level review Guild Creation Applications and may administer any Guild.
	const int guildStaffLevel = LVL_GOD;

	//Longest rank name the guildRank table can hold.
	const int maxGuildRankNameLength = 20;

	//Longest message a player or Guild may attach to a join application.
	const int maxGuildJoinApplicationMessageLength = 255;

	bool isGuildStaff(EditorInterfaceInstance *i)
	{
		return GET_LEVEL(i->ch) >= guildStaffLevel;
	}

	std::string getPlayerName(int userId)
	{
		auto playerIndex = CharacterUtil::getPlayerIndexByUserId(userId);

		return playerIndex == nullptr ? std::string("<Deleted>") : playerIndex->name;
	}

	//Reads the number out of input such as "U12" or "r3". Empty if there is no number after the first letter.
	std::optional<int> getIdAfterPrefix(const std::string &input)
	{
		if(input.size() < 2)
			return std::optional<int>();

		std::string idString = input.substr(1);

		if(!MiscUtil::isInt(idString))
			return std::optional<int>();

		return MiscUtil::convert<int>(idString);
	}

	//May this player act with the given privilege in the Guild? Staff always may.
	bool hasGuildPrivilege(EditorInterfaceInstance *i, Guild *guild, GuildPrivilege *guildPrivilege)
	{
		return isGuildStaff(i) || GuildUtil::get()->hasPrivilege(guild->getId(), i->getUserId(), guildPrivilege);
	}

	//The names of the privileges a rank carries, for display.
	std::string getGuildRankPrivilegeNames(int guildRankId)
	{
		std::string names;

		for(auto guildPrivilegeIter = GuildPrivilege::getStartIterator();guildPrivilegeIter != GuildPrivilege::getEndIterator();++guildPrivilegeIter)
		{
			if(GuildUtil::get()->guildRankHasPrivilege(guildRankId, *guildPrivilegeIter))
				names += (names.empty() ? "" : ", ") + (*guildPrivilegeIter)->getStandardName();
		}

		return names.empty() ? std::string("<None>") : names;
	}
}

GuildEditorInterface::GuildEditorInterface() : EditorInterface()
{
	mainMenu = addNewMenu();

	auto guildCreationApplicationsMenu = addNewMenu();
	auto guildApplicationViewMenu = addNewMenu();
	auto guildApplicationCreateMenu = addNewMenu();
	auto guildApplicationApproveMenu = addNewMenu();
	auto guildApplicationApproveSignatureMenu = addNewMenu();
	auto guildApplicationDenySignatureMenu = addNewMenu();
	auto denyApplicationMenu = addNewMenu();
	auto guildJoinApplicationsMenu = addNewMenu();
	auto guildJoinApplicationViewGuildMenu = addNewMenu();
	auto guildJoinApplicationCreateApplicationMenu = addNewMenu();
	auto guildJoinViewJoinApplicationMenu = addNewMenu();
	auto manageGuildMenu = addNewMenu();
	auto guildRankEditMenu = addNewMenu();
	auto guildRankSaveConfirmationMenu = addNewMenu();
	auto guildMemberMenu = addNewMenu();
	auto guildJoinApplicationReviewMenu = addNewMenu();
	auto administerGuildsMenu = addNewMenu();

	//The Guild being managed, provided it is still active and this player is a member of it (or is staff).
	//Every management menu checks this first: a player can be removed, or the Guild disbanded, while they sit in a menu.
	auto getManagedGuild = [this](EditorInterfaceInstance *i) -> Guild*
	{
		auto guild = GuildUtil::get()->getGuild(getData(i)->getGuildId());

		if(guild == nullptr || guild->getStatus() != GuildStatus::active)
			return nullptr;
		if(isGuildStaff(i) || GuildUtil::get()->getActiveUserGuild(guild->getId(), i->getUserId()) != nullptr)
			return guild;

		return nullptr;
	};

	//Leave a menu whose subject is gone, and show the one beneath it.
	auto leaveStaleMenu = [](EditorInterfaceInstance *i, const char *message) -> EditorInterfaceMenu*
	{
		i->send("%s\r\n\r\n", message);
		return i->popAndDisplay();
	};

	const char *guildUnavailableMessage = "That Guild is no longer available to you.";

	//A yes/no question. `onYes` performs the action and is responsible for leaving the menu.
	auto addConfirmationMenu = [this](
		const std::function<std::string(EditorInterfaceInstance *)> &getPrompt,
		const std::function<EditorInterfaceMenu *(EditorInterfaceInstance *)> &onYes
	) -> EditorInterfaceMenu*
	{
		auto menu = addNewMenu();

		menu->setPrintOperator([=](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			return i->send("%s (Y/N): ", getPrompt(i).c_str());
		});

		menu->setParseOperator([=](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			switch(i->firstLetter)
			{
			case 'Y':	return onYes(i);
			case 'N':	return i->popAndDisplay();
			default:	return i->invalidOption();
			}
		});

		return menu;
	};

	/***************************** Value Input Menus *****************************/

	auto denyApplicationReasonMenu = addMenu(createValueInputMenu(
		"Enter your reason for denying this application: ",
		inputLengthValidator(1, GuildUtil::get()->getMaxDeniedReasonLength(), "The reason you enter must be between 1 and 255 characters."),
		[=, this](EditorInterfaceInstance *i) { getData(i)->setApplicationDenialReason(i->input); }
	));

	auto newGuildNameMenu = addMenu(createValueInputMenu(
		"Enter the name of the new Guild: ",
		inputLengthValidator(1, GuildUtil::get()->getMaxGuildNameLength(), "The guild name must be between 1 and 40 characters."),
		[=, this](EditorInterfaceInstance *i) { getData(i)->setNewGuildName(i->input); }
	));

	auto newGuildDescriptionMenu = addMenu(createValueInputMenu(
		"Enter the description of the new Guild: ",
		inputLengthValidator(1, GuildUtil::get()->getMaxGuildDescriptionLength(), "The guild description must be between 1 and 255 characters."),
		[=, this](EditorInterfaceInstance *i) { getData(i)->setNewGuildDescription(i->input); }
	));

	auto searchGuildsMenu = addMenu(createValueInputMenu(
		"Enter part of the name of the Guild you are looking for: ",
		inputLengthValidator(1, GuildUtil::get()->getMaxGuildNameLength(), "Enter between 1 and 40 characters."),
		[=, this](EditorInterfaceInstance *i) { getData(i)->setGuildSearchText(i->input); }
	));

	auto guildRankNameMenu = addMenu(createValueInputMenu(
		"Enter the name of the rank: ",
		inputLengthValidator(1, maxGuildRankNameLength, "The rank name must be between 1 and 20 characters."),
		[=, this](EditorInterfaceInstance *i)
		{
			auto data = getData(i);

			if(data->getGuildRank() != nullptr)
			{
				data->getGuildRank()->setName(i->input);
				data->setGuildRankChanged(true);
			}
		}
	));

	auto guildDescriptionMenu = addMenu(createValueInputMenu(
		"Enter the new description of the Guild: ",
		inputLengthValidator(1, GuildUtil::get()->getMaxGuildDescriptionLength(), "The guild description must be between 1 and 255 characters."),
		[=, this](EditorInterfaceInstance *i)
		{
			auto guild = getManagedGuild(i);

			if(guild != nullptr && hasGuildPrivilege(i, guild, GuildPrivilege::manageGuild))
				GuildUtil::get()->setGuildDescription(game->getConnection(), guild->getId(), i->input);
		}
	));

	auto messageFromGuildMenu = addMenu(createValueInputMenu(
		"Enter a message for the applicant: ",
		inputLengthValidator(1, maxGuildJoinApplicationMessageLength, "The message must be between 1 and 255 characters."),
		[=, this](EditorInterfaceInstance *i) { getData(i)->setMessageFromGuild(i->input); }
	));

	/***************************** Manage Guild: Ranks *****************************/

	//Store the rank being edited. Returns false, having told the player why, if it cannot be saved.
	auto saveEditedGuildRank = [=, this](EditorInterfaceInstance *i) -> bool
	{
		auto data = getData(i);
		auto guild = getManagedGuild(i);
		auto guildRank = data->getGuildRank();

		if(guild == nullptr || guildRank == nullptr || !hasGuildPrivilege(i, guild, GuildPrivilege::manageRanks))
		{
			i->send("You are no longer able to manage the ranks of this Guild.\r\n\r\n");
			return false;
		}
		if(guildRank->getName().empty())
		{
			i->send("You must first give the rank a name.\r\n\r\n");
			return false;
		}

		for(auto otherGuildRank : GuildUtil::get()->getGuildRanks(guild->getId(), {GuildRankStatus::active}))
		{
			if(otherGuildRank->getId() != guildRank->getId() && !str_cmp(otherGuildRank->getName(), guildRank->getName()))
			{
				i->send("Your Guild already has a rank with that name.\r\n\r\n");
				return false;
			}
		}

		if(!guildRank->isNew())
		{
			auto storedGuildRank = GuildUtil::get()->getGuildRank(guildRank->getId());

			if(storedGuildRank == nullptr || storedGuildRank->getStatus() != GuildRankStatus::active)
			{
				i->send("That rank no longer exists.\r\n\r\n");
				return false;
			}

			bool hadManageRanks = GuildUtil::get()->guildRankHasPrivilege(guildRank->getId(), GuildPrivilege::manageRanks);
			bool keepsManageRanks = data->guildRankPrivilegeIds.count(GuildPrivilege::manageRanks->getValue()) != 0;

			if(hadManageRanks && !keepsManageRanks && !isGuildStaff(i) && !GuildUtil::get()->hasRankManagerExcluding(guild->getId(), std::optional<int>(), guildRank->getId()))
			{
				i->send("You cannot take `%s` away from this rank: nobody else in the Guild would be able to manage ranks.\r\n\r\n", GuildPrivilege::manageRanks->getStandardName().c_str());
				return false;
			}
		}

		GuildUtil::get()->saveGuildRank(game->getConnection(), *guildRank, data->guildRankPrivilegeIds, i->getUserId());

		i->send("%s%sThe rank `%s` has been saved.%s\r\n\r\n", bld, grn, guildRank->getName().c_str(), nrm);

		return true;
	};

	guildRankSaveConfirmationMenu->setPrintOperator(DEFINE_EI_PRINT_OPERATOR
	{
		return i->send("Do you wish to save the changes you made to this rank? (Y/N): ");
	});

	guildRankSaveConfirmationMenu->setParseOperator(DEFINE_EI_PARSE_OPERATOR
	{
		switch(i->firstLetter)
		{
		case 'Y':
			if(!saveEditedGuildRank(i))
				return i->popAndDisplay();//Back to the rank so that the problem can be fixed.
			break;
		case 'N':
			break;//Do nothing since we're not saving anything!
		default: return i->invalidOption();
		}

		i->pop();//Since we're in a confirmation dialog, go back one first.
		return i->popAndDisplay();//And back again.
	});

	auto deleteGuildRankMenu = addConfirmationMenu(
		[=, this](EditorInterfaceInstance *i) -> std::string
		{
			auto guildRank = getData(i)->getGuildRank();

			return std::string("Are you sure that you wish to delete the rank `") + (guildRank ? guildRank->getName() : std::string()) + "`? Members holding it will be left without a rank.";
		},
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			auto guild = getManagedGuild(i);
			auto guildRank = getData(i)->getGuildRank();

			if(guild == nullptr || guildRank == nullptr || guildRank->isNew() || !hasGuildPrivilege(i, guild, GuildPrivilege::manageRanks))
				return i->popAndDisplay();

			if(!isGuildStaff(i)
				&& GuildUtil::get()->guildRankHasPrivilege(guildRank->getId(), GuildPrivilege::manageRanks)
				&& !GuildUtil::get()->hasRankManagerExcluding(guild->getId(), std::optional<int>(), guildRank->getId()))
			{
				i->send("You cannot delete this rank: nobody else in the Guild would be able to manage ranks.\r\n\r\n");
				return i->popAndDisplay();
			}

			GuildUtil::get()->removeGuildRank(game->getConnection(), i->getUserId(), guildRank->getId());

			i->send("%s%sThe rank `%s` has been deleted.%s\r\n\r\n", bld, red, guildRank->getName().c_str(), nrm);

			i->pop();//The confirmation.
			return i->popAndDisplay();//The rank that no longer exists.
		}
	);

	guildRankEditMenu->setPrintOperator(DEFINE_EI_PRINT_OPERATOR
	{
		auto data = getData(i);
		auto guild = getManagedGuild(i);
		auto guildRank = data->getGuildRank();

		if(guild == nullptr || guildRank == nullptr || !hasGuildPrivilege(i, guild, GuildPrivilege::manageRanks))
			return leaveStaleMenu(i, "You are no longer able to manage the ranks of this Guild.");

		i->send(" ~~ %s Guild Rank ~~\r\n\r\n", guildRank->isNew() ? "Add" : "Edit");

		if(guildRank->isNew())
			i->send("ID            : %s<New>%s\r\n", cyn, nrm);
		else
			i->send("ID            : %s%d%s\r\n", cyn, guildRank->getId(), nrm);

		i->send("Name          : %s%s%s\r\n", cyn, guildRank->getName().empty() ? "<Not Set>" : guildRank->getName().c_str(), nrm);

		if(!guildRank->isNew())
		{
			i->send(
				"Created       : %s%s%s\r\n"
				"Last Mod. Date: %s%s%s\r\n"
				"Last Mod. By  : %s%s%s\r\n",
				cyn, MiscUtil::formatDateYYYYdmmdddHHcMMcSS(guildRank->getCreatedDatetime()).c_str(), nrm,
				cyn, MiscUtil::formatDateYYYYdmmdddHHcMMcSS(guildRank->getStatusLastModifiedDatetime()).c_str(), nrm,
				cyn, getPlayerName(guildRank->getStatusLastModifiedByUserId()).c_str(), nrm
			);
		}

		i->send("\r\n");
		i->send("The following privileges are set for this rank:\r\n\r\n");

		TextTableBuilder privilegeTableBuilder;

		privilegeTableBuilder
			.startRow()
			->put("ID")
			->put("Description")
			->put("Is Enabled");

		for(auto guildPrivilegeIter = GuildPrivilege::getStartIterator();guildPrivilegeIter != GuildPrivilege::getEndIterator();++guildPrivilegeIter)
		{
			auto guildPrivilege = (*guildPrivilegeIter);
			bool isEnabled = data->guildRankPrivilegeIds.count(guildPrivilege->getValue()) != 0;

			privilegeTableBuilder
				.startRow()
				->put(cyn)->append(guildPrivilege->getValue())->append(nrm)
				->put(guildPrivilege->getStandardName())
				->put(bld)->append(isEnabled ? grn : red)->append(StringUtil::yesNo(isEnabled))->append(nrm);
		}

		i->send("%s\r\n\r\n", privilegeTableBuilder.build().c_str());
		i->send("%sN%s) Name\r\n", cyn, nrm);
		i->send("%sS%s) Save and Exit\r\n", cyn, nrm);
		if(!guildRank->isNew())
			i->send("%sD%s) Delete Rank\r\n", cyn, nrm);
		i->send("%sQ%s) Quit\r\n\r\n", cyn, nrm);

		return i->send("Enter an option, or a privilege ID from the table above to toggle: ");
	});

	guildRankEditMenu->setParseOperator(DEFINE_EI_PARSE_OPERATOR
	{
		auto data = getData(i);
		auto guild = getManagedGuild(i);
		auto guildRank = data->getGuildRank();

		if(guild == nullptr || guildRank == nullptr || !hasGuildPrivilege(i, guild, GuildPrivilege::manageRanks))
			return leaveStaleMenu(i, "You are no longer able to manage the ranks of this Guild.");

		switch(i->firstLetter)
		{
			case 'N': return i->pushAndDisplay(guildRankNameMenu);
			case 'S': return saveEditedGuildRank(i) ? i->popAndDisplay() : i->print();
			case 'Q': return data->getGuildRankChanged() ? i->pushAndDisplay(guildRankSaveConfirmationMenu) : i->popAndDisplay();
			case 'D':
				if(guildRank->isNew())
					return i->invalidOption();

				return i->pushAndDisplay(deleteGuildRankMenu);
			default:
			{
				if(!MiscUtil::isInt(i->input))
					return i->invalidOption();

				auto guildPrivilege = GuildPrivilege::getEnumByValue(MiscUtil::convert<int>(i->input));

				if(guildPrivilege == nullptr)
					return i->invalidOption();

				if(data->guildRankPrivilegeIds.count(guildPrivilege->getValue()) != 0)
					data->guildRankPrivilegeIds.erase(guildPrivilege->getValue());
				else
					data->guildRankPrivilegeIds.insert(guildPrivilege->getValue());

				data->setGuildRankChanged(true);

				return i->print();
			}
		}
	});

	guildRankEditMenu->setCleanupOperator(DEFINE_EI_CLEANUP_OPERATOR
	{
		auto data = getData(i);

		data->setGuildRank(nullptr);
		data->setGuildRankChanged(false);
		data->guildRankPrivilegeIds.clear();
	});

	/***************************** Manage Guild: Members *****************************/

	//The member being viewed, provided they are still an active member of the Guild being managed.
	auto getViewedUserGuild = [=, this](EditorInterfaceInstance *i, Guild *guild) -> UserGuild*
	{
		auto userGuild = GuildUtil::get()->getUserGuild(getData(i)->getUserGuildId());

		if(guild == nullptr || userGuild == nullptr || !userGuild->getStatus()->getIsActive() || userGuild->getGuildId() != guild->getId())
			return nullptr;

		return userGuild;
	};

	//True if giving the member this rank (or none) would leave nobody in the Guild able to manage ranks.
	auto wouldLoseLastRankManager = [](EditorInterfaceInstance *i, Guild *guild, UserGuild *userGuild, const std::optional<int> &newGuildRankId) -> bool
	{
		if(isGuildStaff(i))
			return false;
		if(!GuildUtil::get()->hasPrivilege(guild->getId(), userGuild->getUserId(), GuildPrivilege::manageRanks))
			return false;
		if(newGuildRankId && GuildUtil::get()->guildRankHasPrivilege(newGuildRankId.value(), GuildPrivilege::manageRanks))
			return false;

		return !GuildUtil::get()->hasRankManagerExcluding(guild->getId(), userGuild->getId(), std::optional<int>());
	};

	auto removeGuildMemberMenu = addConfirmationMenu(
		[=, this](EditorInterfaceInstance *i) -> std::string
		{
			auto userGuild = GuildUtil::get()->getUserGuild(getData(i)->getUserGuildId());

			return std::string("Are you sure that you wish to remove ") + (userGuild ? getPlayerName(userGuild->getUserId()) : std::string("this member")) + " from the Guild?";
		},
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			auto guild = getManagedGuild(i);
			auto userGuild = getViewedUserGuild(i, guild);

			if(userGuild == nullptr || userGuild->getUserId() == i->getUserId() || !hasGuildPrivilege(i, guild, GuildPrivilege::removeGuildMembers))
				return i->popAndDisplay();

			std::string memberName = getPlayerName(userGuild->getUserId());

			GuildUtil::get()->removeUserFromGuild(game->getConnection(), userGuild->getId());

			i->send("%s%s%s has been removed from the Guild.%s\r\n\r\n", bld, red, memberName.c_str(), nrm);

			return i->popAndDisplay();//The member menu sees that the member is gone and leaves too.
		}
	);

	guildMemberMenu->setPrintOperator(DEFINE_EI_PRINT_OPERATOR
	{
		auto guild = getManagedGuild(i);
		auto userGuild = getViewedUserGuild(i, guild);

		if(guild == nullptr)
			return leaveStaleMenu(i, guildUnavailableMessage);
		if(userGuild == nullptr)
			return leaveStaleMenu(i, "That player is no longer a member of the Guild.");

		GuildRank *currentGuildRank = userGuild->getGuildRankId() ? GuildUtil::get()->getGuildRank(userGuild->getGuildRankId().value()) : nullptr;
		bool isSelf = userGuild->getUserId() == i->getUserId();
		bool canManageRanks = hasGuildPrivilege(i, guild, GuildPrivilege::manageRanks);

		i->send(" ~~ Guild Member: %s ~~\r\n\r\n", getPlayerName(userGuild->getUserId()).c_str());

		i->send("Member ID: %s%d%s\r\n", yel, userGuild->getId(), nrm);
		i->send("Rank     : %s%s%s\r\n", yel, currentGuildRank ? currentGuildRank->getName().c_str() : "<No Rank>", nrm);
		i->send("Joined   : %s%s%s\r\n", yel, MiscUtil::formatDateYYYYdmmdddHHcMMcSS(userGuild->getJoinedDatetime()).c_str(), nrm);

		i->send("\r\n");

		if(canManageRanks)
		{
			auto guildRanks = GuildUtil::get()->getGuildRanks(guild->getId(), {GuildRankStatus::active});

			if(!guildRanks.empty())
			{
				TextTableBuilder builder;

				builder.startRow()->put("ID")->put("Rank")->put("Privileges");

				for(auto guildRank : guildRanks)
				{
					builder.startRow()
						->put(cyn)->append("R")->append(guildRank->getId())->append(nrm)
						->put(guildRank->getName())
						->put(getGuildRankPrivilegeNames(guildRank->getId()));
				}

				i->send("%s\r\n\r\n", builder.build().c_str());
				i->send("Enter a rank ID from the table above to give this member that rank.\r\n");
			}

			if(currentGuildRank != nullptr)
				i->send("%sN%s) Take Away Rank\r\n", cyn, nrm);
		}

		if(!isSelf && hasGuildPrivilege(i, guild, GuildPrivilege::removeGuildMembers))
			i->send("%sK%s) Remove from Guild\r\n", cyn, nrm);

		i->send("%sQ%s) Quit\r\n\r\n", cyn, nrm);

		return i->send("Enter an option: ");
	});

	guildMemberMenu->setParseOperator(DEFINE_EI_PARSE_OPERATOR
	{
		auto guild = getManagedGuild(i);
		auto userGuild = getViewedUserGuild(i, guild);

		if(guild == nullptr)
			return leaveStaleMenu(i, guildUnavailableMessage);
		if(userGuild == nullptr)
			return leaveStaleMenu(i, "That player is no longer a member of the Guild.");

		switch(i->firstLetter)
		{
		case 'R':
		case 'N':
		{
			std::optional<int> newGuildRankId;

			if(!hasGuildPrivilege(i, guild, GuildPrivilege::manageRanks))
				return i->send("You do not have the privilege to manage the ranks of this Guild.\r\n\r\n");

			if(i->firstLetter == 'R')
			{
				newGuildRankId = getIdAfterPrefix(i->input);

				auto guildRank = newGuildRankId ? GuildUtil::get()->getGuildRank(newGuildRankId.value()) : nullptr;

				if(guildRank == nullptr || guildRank->getGuildId() != guild->getId() || guildRank->getStatus() != GuildRankStatus::active)
					return i->invalidOption();
			}
			else if(i->input.size() != 1)
				return i->invalidOption();

			if(wouldLoseLastRankManager(i, guild, userGuild, newGuildRankId))
				return i->send("You cannot do that: nobody else in the Guild would be able to manage ranks.\r\n\r\n");

			GuildUtil::get()->setUserGuildRank(game->getConnection(), userGuild->getId(), newGuildRankId);

			if(userGuild->getUserId() != i->getUserId())
			{
				GuildUtil::get()->notifyUser(
					userGuild->getUserId(),
					newGuildRankId
						? std::string("Your rank in the Guild `") + guild->getName() + "` is now `" + GuildUtil::get()->getGuildRank(newGuildRankId.value())->getName() + "`."
						: std::string("You no longer hold a rank in the Guild `") + guild->getName() + "`."
				);
			}

			i->send("%s%sThe member's rank has been changed.%s\r\n\r\n", bld, grn, nrm);

			return i->print();
		}
		case 'K':
			if(i->input.size() != 1)
				return i->invalidOption();
			if(!hasGuildPrivilege(i, guild, GuildPrivilege::removeGuildMembers))
				return i->send("You do not have the privilege to remove members from this Guild.\r\n\r\n");
			if(userGuild->getUserId() == i->getUserId())
				return i->send("You cannot remove yourself. Use the Leave Guild option instead.\r\n\r\n");
			if(wouldLoseLastRankManager(i, guild, userGuild, std::optional<int>()))
				return i->send("You cannot remove this member: nobody else in the Guild would be able to manage ranks.\r\n\r\n");

			return i->pushAndDisplay(removeGuildMemberMenu);
		case 'Q':	return i->popAndDisplay();
		default:	return i->invalidOption();
		}
	});

	/***************************** Manage Guild: Reviewing Join Applications *****************************/

	//The application being reviewed, provided it still awaits review and belongs to the Guild being managed.
	auto getReviewedGuildJoinApplication = [=, this](EditorInterfaceInstance *i, Guild *guild) -> GuildJoinApplication*
	{
		auto application = GuildUtil::get()->getGuildJoinApplication(getData(i)->getGuildJoinApplicationId());

		if(guild == nullptr || application == nullptr || application->getGuildId() != guild->getId() || application->getStatus() != GuildJoinApplicationStatus::reviewing)
			return nullptr;

		return application;
	};

	guildJoinApplicationReviewMenu->setPrintOperator(DEFINE_EI_PRINT_OPERATOR
	{
		auto data = getData(i);
		auto guild = getManagedGuild(i);
		auto application = getReviewedGuildJoinApplication(i, guild);

		if(guild == nullptr || !hasGuildPrivilege(i, guild, GuildPrivilege::approveNewGuildMembers))
			return leaveStaleMenu(i, "You are no longer able to review applications to this Guild.");
		if(application == nullptr)
			return leaveStaleMenu(i, "That application is no longer awaiting review.");

		i->send(" ~~ Review Application to Join the Guild ~~\r\n\r\n");

		i->send("ID                 : %s%d%s\r\n"
				"Applicant          : %s%s%s\r\n"
				"Submitted          : %s%s%s\r\n"
				"Message To Guild   : %s%s%s\r\n"
				"Message To Send    : %s%s%s\r\n\r\n",
				yel, application->getId(), nrm,
				yel, getPlayerName(application->getUserId()).c_str(), nrm,
				yel, MiscUtil::formatDateYYYYdmmdddHHcMMcSS(application->getCreatedDatetime()).c_str(), nrm,
				yel, application->getMessageToGuild().c_str(), nrm,
				yel, data->getMessageFromGuild().empty() ? "<None>" : data->getMessageFromGuild().c_str(), nrm
		);

		i->send("%sA%s) Approve Application\r\n", cyn, nrm);
		i->send("%sD%s) Deny Application\r\n", cyn, nrm);
		i->send("%sM%s) Message for the Applicant\r\n", cyn, nrm);
		i->send("%sQ%s) Quit\r\n\r\n", cyn, nrm);

		return i->send("Enter an option: ");
	});

	guildJoinApplicationReviewMenu->setParseOperator(DEFINE_EI_PARSE_OPERATOR
	{
		auto data = getData(i);
		auto guild = getManagedGuild(i);
		auto application = getReviewedGuildJoinApplication(i, guild);

		if(guild == nullptr || !hasGuildPrivilege(i, guild, GuildPrivilege::approveNewGuildMembers))
			return leaveStaleMenu(i, "You are no longer able to review applications to this Guild.");
		if(application == nullptr)
			return leaveStaleMenu(i, "That application is no longer awaiting review.");

		std::optional<std::string> messageFromGuild;

		if(!data->getMessageFromGuild().empty())
			messageFromGuild = data->getMessageFromGuild();

		switch(i->firstLetter)
		{
		case 'A':
			if(!GuildUtil::get()->getActiveUserGuildsByUserId(application->getUserId()).empty())
				return i->send("That player has joined another Guild since applying. You can only deny this application.\r\n\r\n");

			GuildUtil::get()->approveGuildJoinApplication(game->getConnection(), application->getId(), i->getUserId(), messageFromGuild);

			i->send("%s%s%s is now a member of the Guild.%s\r\n\r\n", bld, grn, getPlayerName(application->getUserId()).c_str(), nrm);

			return i->popAndDisplay();
		case 'D':
			GuildUtil::get()->denyGuildJoinApplication(game->getConnection(), application->getId(), i->getUserId(), messageFromGuild);

			i->send("%s%sThe application has been denied.%s\r\n\r\n", bld, red, nrm);

			return i->popAndDisplay();
		case 'M':	return i->pushAndDisplay(messageFromGuildMenu);
		case 'Q':	return i->popAndDisplay();
		default:	return i->invalidOption();
		}
	});

	guildJoinApplicationReviewMenu->setCleanupOperator(DEFINE_EI_CLEANUP_OPERATOR
	{
		getData(i)->setMessageFromGuild("");
	});

	/***************************** Manage Guild *****************************/

	auto leaveGuildMenu = addConfirmationMenu(
		[=, this](EditorInterfaceInstance *i) -> std::string
		{
			auto guild = getManagedGuild(i);

			if(guild != nullptr && GuildUtil::get()->getNumberOfActiveGuildMembers(guild->getId()) <= 1)
				return "You are the last member of this Guild: leaving will disband it. Are you sure that you wish to leave?";

			return "Are you sure that you wish to leave your Guild?";
		},
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			auto guild = getManagedGuild(i);
			auto userGuild = guild ? GuildUtil::get()->getActiveUserGuild(guild->getId(), i->getUserId()) : nullptr;

			if(userGuild == nullptr)
				return i->popAndDisplay();

			std::string guildName = guild->getName();

			GuildUtil::get()->leaveGuild(game->getConnection(), userGuild->getId());

			i->send("%s%sYou have left the Guild `%s`.%s\r\n\r\n", bld, red, guildName.c_str(), nrm);

			return i->popAndDisplay();//The Guild menu sees that we are no longer a member and leaves too.
		}
	);

	auto disbandGuildMenu = addConfirmationMenu(
		[=, this](EditorInterfaceInstance *i) -> std::string
		{
			auto guild = getManagedGuild(i);

			return std::string("Disbanding removes every member and cannot be undone. Are you sure that you wish to disband the Guild `") + (guild ? guild->getName() : std::string()) + "`?";
		},
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			auto guild = getManagedGuild(i);

			if(guild == nullptr || !hasGuildPrivilege(i, guild, GuildPrivilege::manageGuild))
				return i->popAndDisplay();

			MudLog(BRF, MAX(GET_INVIS_LEV(i->ch), LVL_APPR), TRUE, "%s has disbanded the Guild `%s` (#%d).", GET_NAME(i->ch), guild->getName().c_str(), guild->getId());

			GuildUtil::get()->abandonGuild(game->getConnection(), guild->getId());

			i->send("%s%sThe Guild `%s` has been disbanded.%s\r\n\r\n", bld, red, guild->getName().c_str(), nrm);

			return i->popAndDisplay();//The Guild menu sees that the Guild is gone and leaves too.
		}
	);

	manageGuildMenu->setPreReqOperator(DEFINE_EI_PRE_REQ_OPERATOR
	{
		return getManagedGuild(i) == nullptr ? std::string("You must first join a Guild!") : std::optional<std::string>();
	});

	manageGuildMenu->setPrintOperator(DEFINE_EI_PRINT_OPERATOR
	{
		auto guild = getManagedGuild(i);

		if(guild == nullptr)
			return leaveStaleMenu(i, guildUnavailableMessage);

		bool isMember = GuildUtil::get()->getActiveUserGuild(guild->getId(), i->getUserId()) != nullptr;

		i->send(" ~~ Viewing %s Guild: %s%s%s ~~\r\n\r\n", isMember ? "Your" : "the", yel, guild->getName().c_str(), nrm);

		i->send("Guild ID     : %s%d%s\r\n", yel, guild->getId(), nrm);
		i->send("Name         : %s%s%s\r\n", yel, guild->getName().c_str(), nrm);
		i->send("Description  : %s%s%s\r\n", yel, guild->getDescription().c_str(), nrm);
		i->send("Created      : %s%s%s\r\n", yel, MiscUtil::formatDateYYYYdmmdddHHcMMcSS(guild->getCreatedDatetime()).c_str(), nrm);
		i->send("Created By   : %s%s%s\r\n", yel, getPlayerName(guild->getCreatedByUserId()).c_str(), nrm);
		i->send("Status       : %s%s%s\r\n", yel, guild->getStatus()->getStandardName().c_str(), nrm);
		i->send("Last Modified: %s%s%s\r\n", yel, MiscUtil::formatDateYYYYdmmdddHHcMMcSS(guild->getStatusLastModifiedDatetime()).c_str(), nrm);
		i->send("Members      : %s%d%s\r\n", yel, GuildUtil::get()->getNumberOfActiveGuildMembers(guild->getId()), nrm);

		i->send("\r\n");

		i->send("The following members are currently in the Guild:\r\n\r\n");

		TextTableBuilder userListBuilder;

		userListBuilder.startRow()->put("ID")->put("Name")->put("Rank")->put("Joined");

		for(auto userGuild : GuildUtil::get()->getActiveUserGuildsByGuildId(guild->getId()))
		{
			GuildRank *guildRank = nullptr;

			if(userGuild->getGuildRankId())
				guildRank = GuildUtil::get()->getGuildRank(userGuild->getGuildRankId().value());

			userListBuilder.startRow()
				->put(cyn)->append("U")->append(userGuild->getId())->append(nrm)
				->put(getPlayerName(userGuild->getUserId()))
				->put(guildRank ? guildRank->getName().c_str() : "<No Rank>")
				->put(MiscUtil::formatDateYYYYdmmdddHHcMMcSS(userGuild->getJoinedDatetime()));
		}

		i->send("%s\r\n\r\n", userListBuilder.build().c_str());

		if(hasGuildPrivilege(i, guild, GuildPrivilege::approveNewGuildMembers))
		{
			auto applications = GuildUtil::get()->getGuildJoinApplications(std::optional<int>(), guild->getId(), {GuildJoinApplicationStatus::reviewing});

			if(applications.empty())
				i->send("No applications to join the Guild are awaiting review.\r\n\r\n");
			else
			{
				i->send("The following applications are awaiting review:\r\n\r\n");

				TextTableBuilder applicationsBuilder;

				applicationsBuilder.startRow()
					->put("ID")
					->put("Name")
					->put("Submitted")
					->put("Message");

				for(auto application : applications)
				{
					applicationsBuilder.startRow()
						->put(cyn)->append("A")->append(application->getId())->append(nrm)
						->put(getPlayerName(application->getUserId()))
						->put(MiscUtil::formatDateYYYYdmmdddHHcMMcSS(application->getCreatedDatetime()))
						->put(StringUtil::truncateWithEllipses(application->getMessageToGuild(), 40));
				}

				i->send("%s\r\n\r\n", applicationsBuilder.build().c_str());
			}
		}

		auto guildRanks = GuildUtil::get()->getGuildRanks(guild->getId(), {GuildRankStatus::active});

		if(guildRanks.empty())
			i->send("The Guild has no ranks.\r\n\r\n");
		else
		{
			i->send("The Guild has the following ranks:\r\n\r\n");

			TextTableBuilder builder;

			builder.startRow()
				->put("ID")
				->put("Name")
				->put("Privileges")
				->put("Last Modified Date")
				->put("Last Modified By");

			for(auto guildRank : guildRanks)
			{
				builder.startRow()
					->put(cyn)->append("R")->append(guildRank->getId())->append(nrm)
					->put(guildRank->getName())
					->put(getGuildRankPrivilegeNames(guildRank->getId()))
					->put(MiscUtil::formatDateYYYYdmmdddHHcMMcSS(guildRank->getStatusLastModifiedDatetime()))
					->put(getPlayerName(guildRank->getStatusLastModifiedByUserId()));
			}

			i->send("%s\r\n\r\n", builder.build().c_str());
		}

		if(isMember)
			i->send("%sL%s) Leave Guild\r\n", cyn, nrm);
		if(hasGuildPrivilege(i, guild, GuildPrivilege::manageRanks))
			i->send("%sR%s) Add Rank\r\n", cyn, nrm);
		if(hasGuildPrivilege(i, guild, GuildPrivilege::manageGuild))
		{
			i->send("%sE%s) Edit Description\r\n", cyn, nrm);
			i->send("%sD%s) Disband Guild\r\n", cyn, nrm);
		}
		i->send("%sQ%s) Quit\r\n\r\n", cyn, nrm);

		return i->send("Enter an option, or a member, application or rank ID from the tables above: ");
	});

	manageGuildMenu->setParseOperator(DEFINE_EI_PARSE_OPERATOR
	{
		auto data = getData(i);
		auto guild = getManagedGuild(i);

		if(guild == nullptr)
			return leaveStaleMenu(i, guildUnavailableMessage);

		bool hasId = i->input.size() > 1;

		switch(i->firstLetter)
		{
		case 'U':
		{
			auto userGuildId = getIdAfterPrefix(i->input);
			auto userGuild = userGuildId ? GuildUtil::get()->getUserGuild(userGuildId.value()) : nullptr;

			if(userGuild == nullptr || userGuild->getGuildId() != guild->getId() || !userGuild->getStatus()->getIsActive())
				return i->invalidOption();

			data->setUserGuildId(userGuild->getId());

			return i->pushAndDisplay(guildMemberMenu);
		}
		case 'A':
		{
			auto applicationId = getIdAfterPrefix(i->input);
			auto application = applicationId ? GuildUtil::get()->getGuildJoinApplication(applicationId.value()) : nullptr;

			if(!hasGuildPrivilege(i, guild, GuildPrivilege::approveNewGuildMembers))
				return i->send("You do not have the privilege to review applications to this Guild.\r\n\r\n");
			if(application == nullptr || application->getGuildId() != guild->getId() || application->getStatus() != GuildJoinApplicationStatus::reviewing)
				return i->invalidOption();

			data->setGuildJoinApplicationId(application->getId());

			return i->pushAndDisplay(guildJoinApplicationReviewMenu);
		}
		case 'R':
		{
			GuildRank *guildRank;

			if(!hasGuildPrivilege(i, guild, GuildPrivilege::manageRanks))
				return i->send("You do not have the privilege to manage the ranks of this Guild.\r\n\r\n");

			data->guildRankPrivilegeIds.clear();
			data->setGuildRankChanged(false);

			if(hasId)
			{//Edit a rank the Guild already has. The editor works on a copy until it is saved.
				auto guildRankId = getIdAfterPrefix(i->input);
				auto storedGuildRank = guildRankId ? GuildUtil::get()->getGuildRank(guildRankId.value()) : nullptr;

				if(storedGuildRank == nullptr || storedGuildRank->getGuildId() != guild->getId() || storedGuildRank->getStatus() != GuildRankStatus::active)
					return i->invalidOption();

				guildRank = new GuildRank(*storedGuildRank);

				for(auto guildRankRole : GuildUtil::get()->getGuildRankRoles(storedGuildRank->getId()))
					data->guildRankPrivilegeIds.insert(guildRankRole->getGuildPrivilege()->getValue());
			}
			else
			{
				guildRank = new GuildRank();

				guildRank->setGuildId(guild->getId());
				guildRank->setCreatedDatetime(DateTime());
				guildRank->setStatus(GuildRankStatus::active);
				guildRank->setStatusLastModifiedByUserId(i->getUserId());
				guildRank->setStatusLastModifiedDatetime(guildRank->getCreatedDatetime());
			}

			data->setGuildRank(guildRank);

			return i->pushAndDisplay(guildRankEditMenu);
		}
		case 'L':
		{
			auto userGuild = GuildUtil::get()->getActiveUserGuild(guild->getId(), i->getUserId());

			if(hasId)
				return i->invalidOption();
			if(userGuild == nullptr)
				return i->send("You are not a member of this Guild.\r\n\r\n");

			//The last member with the power to hand out ranks may not walk away and strand everyone else.
			if(GuildUtil::get()->getNumberOfActiveGuildMembers(guild->getId()) > 1
				&& GuildUtil::get()->hasPrivilege(guild->getId(), i->getUserId(), GuildPrivilege::manageRanks)
				&& !GuildUtil::get()->hasRankManagerExcluding(guild->getId(), userGuild->getId(), std::optional<int>()))
			{
				return i->send("You are the only member able to manage ranks. Give another member a rank with that privilege first, or disband the Guild.\r\n\r\n");
			}

			return i->pushAndDisplay(leaveGuildMenu);
		}
		case 'E':
			if(hasId)
				return i->invalidOption();
			if(!hasGuildPrivilege(i, guild, GuildPrivilege::manageGuild))
				return i->send("You do not have the privilege to change the description of this Guild.\r\n\r\n");

			return i->pushAndDisplay(guildDescriptionMenu);
		case 'D':
			if(hasId)
				return i->invalidOption();
			if(!hasGuildPrivilege(i, guild, GuildPrivilege::manageGuild))
				return i->send("You do not have the privilege to disband this Guild.\r\n\r\n");

			return i->pushAndDisplay(disbandGuildMenu);
		case 'Q':	return i->popAndDisplay();
		default:	return i->invalidOption();
		}
	});

	/***************************** Administer Guilds (Staff) *****************************/

	administerGuildsMenu->setPreReqOperator(DEFINE_EI_PRE_REQ_OPERATOR
	{
		return isGuildStaff(i) ? std::optional<std::string>() : std::string("You are not authorized to perform that operation.");
	});

	administerGuildsMenu->setPrintOperator(DEFINE_EI_PRINT_OPERATOR
	{
		i->send(" ~~ Administer Guilds ~~\r\n\r\n");

		TextTableBuilder builder;

		builder.startRow()
			->put("ID")
			->put("Name")
			->put("Creator")
			->put("Members")
			->put("Created Time");

		for(auto guild : GuildUtil::get()->getGuilds({GuildStatus::active}))
		{
			builder.startRow()
				->put(cyn)->append("G")->append(guild->getId())->append(nrm)
				->put(guild->getName())
				->put(getPlayerName(guild->getCreatedByUserId()))
				->put(GuildUtil::get()->getNumberOfActiveGuildMembers(guild->getId()))
				->put(MiscUtil::formatDateYYYYdmmdddHHcMMcSS(guild->getCreatedDatetime()));
		}

		i->send("%s\r\n\r\n", builder.build().c_str());
		i->send("%sQ%s) Quit\r\n\r\n", cyn, nrm);

		return i->send("Enter an option, or a Guild ID from the table above to manage that Guild: ");
	});

	administerGuildsMenu->setParseOperator(DEFINE_EI_PARSE_OPERATOR
	{
		switch(i->firstLetter)
		{
		case 'Q':	return i->popAndDisplay();
		case 'G':
		{
			auto guildId = getIdAfterPrefix(i->input);
			auto guild = guildId ? GuildUtil::get()->getGuild(guildId.value()) : nullptr;

			if(guild == nullptr || guild->getStatus() != GuildStatus::active)
				return i->invalidOption();

			getData(i)->setGuildId(guild->getId());

			return i->pushAndDisplay(manageGuildMenu);
		}
		default:	return i->invalidOption();
		}
	});

	/***************************** Join a Guild *****************************/

	guildJoinViewJoinApplicationMenu->setPrintOperator(
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			auto data = getData(i);
			auto application = GuildUtil::get()->getGuildJoinApplication(data->getGuildJoinApplicationId());

			if(application == nullptr)
				return leaveStaleMenu(i, "That application could not be found.");

			auto guild = GuildUtil::get()->getGuild(application->getGuildId());

			i->send("ID                : %s%d%s\r\n"
					"Guild             : %s%s%s\r\n"
					"Submitted         : %s%s%s\r\n"
					"Status            : %s%s%s\r\n"
					"Last Modified Date: %s%s%s\r\n"
					"Last Modified By  : %s%s%s\r\n"
					"Message To Guild  : %s%s%s\r\n"
					"Message From Guild: %s%s%s\r\n",
					yel, application->getId(), nrm,
					yel, guild ? guild->getName().c_str() : "<Unknown>", nrm,
					yel, MiscUtil::formatDateYYYYdmmdddHHcMMcSS(application->getCreatedDatetime()).c_str(), nrm,
					yel, application->getStatus()->getStandardName().c_str(), nrm,
					yel, MiscUtil::formatDateYYYYdmmdddHHcMMcSS(application->getStatusLastModifiedDatetime()).c_str(), nrm,
					yel, getPlayerName(application->getStatusLastModifiedByUserId()).c_str(), nrm,
					yel, application->getMessageToGuild().c_str(), nrm,
					yel, application->getMessageFromGuild() ? application->getMessageFromGuild().value().c_str() : "", nrm
			);

			i->send("\r\n");

			if(application->getStatus()->submitterCanRemove())
				i->send("%sR%s) Remove\r\n", cyn, nrm);

			return i->send("%sQ%s) Quit\r\n", cyn, nrm);
		}
	);

	guildJoinViewJoinApplicationMenu->setParseOperator(
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			auto data = getData(i);
			auto application = GuildUtil::get()->getGuildJoinApplication(data->getGuildJoinApplicationId());

			if(application == nullptr)
				return leaveStaleMenu(i, "That application could not be found.");

			auto guild = GuildUtil::get()->getGuild(application->getGuildId());

			switch(i->firstLetter)
			{
			case 'R':
			{
				if(!application->getStatus()->submitterCanRemove())
					return i->invalidOption();

				GuildUtil::get()->removeGuildJoinApplication(game->getConnection(), i->getUserId(), application->getId());

				i->send("%s%sYou have removed your application to the Guild `%s`.%s\r\n\r\n", bld, grn, guild ? guild->getName().c_str() : "<Unknown>", nrm);

				return i->print();
			}
			case 'Q':	return i->popAndDisplay();
			default:	return i->invalidOption();
			}
		}
	);

	guildJoinApplicationCreateApplicationMenu->setPrintOperator(
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			return i->send("Enter a message that you would like to be sent to the Guild you are applying for: ");
		}
	);

	guildJoinApplicationCreateApplicationMenu->setParseOperator(
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			auto data = getData(i);
			auto guild = GuildUtil::get()->getGuild(data->getGuildId());

			if(guild == nullptr || guild->getStatus() != GuildStatus::active)
				return leaveStaleMenu(i, "That Guild is no longer open.");
			if((int)i->input.size() > maxGuildJoinApplicationMessageLength)
			{
				i->send("Your message must be no longer than %d characters.\r\n", maxGuildJoinApplicationMessageLength);
				return i->print();
			}

			GuildUtil::get()->submitGuildJoinApplication(game->getConnection(), i->ch->getUserId(), guild->getId(), i->input);

			i->send("%s%sYou have successfully applied for the Guild `%s`!%s\r\n\r\n", bld, grn, guild->getName().c_str(), nrm);

			return i->popAndDisplay();
		}
	);

	guildJoinApplicationViewGuildMenu->setPrintOperator(
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			auto data = getData(i);
			auto guild = GuildUtil::get()->getGuild(data->getGuildId());

			if(guild == nullptr || guild->getStatus() != GuildStatus::active)
				return leaveStaleMenu(i, "That Guild is no longer open.");

			int numberOfMembers = GuildUtil::get()->getNumberOfActiveGuildMembers(guild->getId());

			i->send("ID         : %s%d%s\r\n"
					"Name       : %s%s%s\r\n"
					"Description: %s%s%s\r\n"
					"Created    : %s%s%s\r\n"
					"Created By : %s%s%s\r\n"
					"Members    : %s%d%s\r\n\r\n"

					"%sA%s) Apply to Join\r\n",
					yel, guild->getId(), nrm,
					yel, guild->getName().c_str(), nrm,
					yel, guild->getDescription().c_str(), nrm,
					yel, MiscUtil::formatDateYYYYdmmdddHHcMMcSS(guild->getCreatedDatetime()).c_str(), nrm,
					yel, getPlayerName(guild->getCreatedByUserId()).c_str(), nrm,
					yel, numberOfMembers, nrm,
					cyn, nrm
			);

			if(!GuildUtil::get()->getGuildJoinApplications(i->getUserId(), data->getGuildId(), GuildJoinApplicationStatus::getStatusesSubmitterCanRemove()).empty())
				i->send("%sR%s) Remove Application\r\n", cyn, nrm);

			return i->send("%sQ%s) Quit\r\n\r\n"

					"Choose an Option: ",
					cyn, nrm
			);
		}
	);

	guildJoinApplicationViewGuildMenu->setParseOperator(
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			auto data = getData(i);
			auto guild = GuildUtil::get()->getGuild(data->getGuildId());

			if(guild == nullptr || guild->getStatus() != GuildStatus::active)
				return leaveStaleMenu(i, "That Guild is no longer open.");

			switch(i->firstLetter)
			{
			case 'A':
			{
				if(guild->getRace() != GET_RACE(i->ch))
					return i->send("You cannot join this Guild because it is for a race other than your own.\r\n");
				if(!GuildUtil::get()->getUserGuildsByUserId(i->ch->getUserId(), {UserGuildStatus::active}).empty())
					return i->send("You are already in another Guild.\r\n");
				if(!GuildUtil::get()->getGuildJoinApplications(i->getUserId(), std::optional<int>(), {GuildJoinApplicationStatus::reviewing}).empty())
					return i->send("You have another pending application to join a Guild.\r\n");
				if(!GuildUtil::get()->getGuildApplications(i->getUserId(), {GuildApplicationStatus::pending, GuildApplicationStatus::reviewing}).empty())
					return i->send("You have another Guild Creation Application that is pending/reviewing.\r\n");//
				if(GET_LEVEL(i->ch) < GuildUtil::get()->getMinimumLevelToJoinGuild())
					return i->send("You must be at least level %d to join a Guild.\r\n", GuildUtil::get()->getMinimumLevelToJoinGuild());
				for(auto signature : GuildUtil::get()->getGuildApplicationSignaturesByUserId(i->getUserId(), {GuildApplicationSignatureStatus::pending, GuildApplicationSignatureStatus::approved}))
				{
					auto guildApplication = GuildUtil::get()->getGuildApplication(signature->getGuildApplicationId());

					if(guildApplication != nullptr && !guildApplication->getStatus()->getApplicationClosed())
						return i->send("You have a signature on a Guild Creation Application that is still open.\r\n");
				}

				return i->pushAndDisplay(guildJoinApplicationCreateApplicationMenu);
			}
			case 'R':
			{
				auto pendingApplications = GuildUtil::get()->getGuildJoinApplications(i->getUserId(), data->getGuildId(), GuildJoinApplicationStatus::getStatusesSubmitterCanRemove());

				if(pendingApplications.empty())
					return i->invalidOption();

				for(auto application : pendingApplications)
				{
					GuildUtil::get()->removeGuildJoinApplication(game->getConnection(), i->getUserId(), application->getId());
				}

				i->send("%s%sYou have removed your pending application to join this Guild.%s\r\n\r\n", bld, red, nrm);
				return i->print();
			}
			case 'Q':	return i->popAndDisplay();
			default:	return i->invalidOption();
			}
		}
	);

	guildJoinApplicationsMenu->setPrintOperator(
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			std::string searchText = StringUtil::allLower(getData(i)->getGuildSearchText());

			i->send(" ~~ Join a Guild ~~\r\n\r\n");

			if(searchText.empty())
				i->send("The following Guilds are open:\r\n\r\n");
			else
				i->send("The following open Guilds have `%s` in their name:\r\n\r\n", getData(i)->getGuildSearchText().c_str());

			TextTableBuilder builder;
			builder.startRow()
				->put("ID")
				->put("Name")
				->put("Creator")
				->put("Members")
				->put("Created Time");

			for(auto guild : GuildUtil::get()->getGuilds({GuildStatus::active}))
			{
				if(guild->getRace() != GET_RACE(i->ch) && GET_LEVEL(i->ch) < LVL_IMMORT)
					continue;
				if(!searchText.empty() && StringUtil::allLower(guild->getName()).find(searchText) == std::string::npos)
					continue;

				builder.startRow()
					->put(cyn)->append("G")->append(guild->getId())->append(nrm)
					->put(guild->getName())
					->put(getPlayerName(guild->getCreatedByUserId()))
					->put(GuildUtil::get()->getNumberOfActiveGuildMembers(guild->getId()))
					->put(MiscUtil::formatDateYYYYdmmdddHHcMMcSS(guild->getCreatedDatetime()));
			}

			i->send("%s\r\n\r\n", builder.build().c_str());

			auto applications = GuildUtil::get()->getGuildJoinApplications(i->getUserId(), std::optional<int>());

			if(applications.empty())
				i->send("You have not submitted any applications to join a Guild.\r\n\r\n");
			else
			{
				TextTableBuilder applicationBuilder;

				applicationBuilder.startRow()
					->put("ID")
					->put("Guild")
					->put("Submitted")
					->put("Status")
					->put("Last Modified By")
					->put("Last Modified Date");

				for(auto application : applications) {

					auto guild = GuildUtil::get()->getGuild(application->getGuildId());

					applicationBuilder.startRow()
						->put(cyn)->append("A")->append(application->getId())->append(nrm)
						->put(guild ? guild->getName().c_str() : "<Unknown>")
						->put(MiscUtil::formatDateYYYYdmmdddHHcMMcSS(application->getCreatedDatetime()))
						->put(application->getStatus()->getStandardName())
						->put(getPlayerName(application->getStatusLastModifiedByUserId()))
						->put(MiscUtil::formatDateYYYYdmmdddHHcMMcSS(application->getStatusLastModifiedDatetime()));
				}

				i->send("%s\r\n\r\n", applicationBuilder.build().c_str());
			}

			i->send("%sS%s) Search Guilds by Name\r\n", cyn, nrm);
			if(!searchText.empty())
				i->send("%sC%s) Clear Search\r\n", cyn, nrm);
			i->send("%sQ%s) Quit\r\n\r\n", cyn, nrm);

			return i->send("Enter an option, or a Guild or application ID from the tables above: ");
		}
	);

	guildJoinApplicationsMenu->setParseOperator(
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			switch(i->firstLetter)
			{
			case 'Q':		return i->popAndDisplay();
			case 'S':		return i->pushAndDisplay(searchGuildsMenu);
			case 'C':
				getData(i)->setGuildSearchText("");
				return i->print();
			case 'G':
			{
				auto guildId = getIdAfterPrefix(i->input);
				auto guild = guildId ? GuildUtil::get()->getGuild(guildId.value()) : nullptr;

				if(guild == nullptr || guild->getStatus() != GuildStatus::active || (guild->getRace() != GET_RACE(i->ch) && GET_LEVEL(i->ch) < LVL_IMMORT))
					return i->invalidOption();

				auto data = getData(i);
				data->setGuildId(guild->getId());

				return i->pushAndDisplay(guildJoinApplicationViewGuildMenu);
			}
			case 'A':
			{
				auto guildJoinApplicationId = getIdAfterPrefix(i->input);
				auto application = guildJoinApplicationId ? GuildUtil::get()->getGuildJoinApplication(guildJoinApplicationId.value()) : nullptr;

				if(application == nullptr || application->getUserId() != i->getUserId())
					return i->invalidOption();

				auto data = getData(i);
				data->setGuildJoinApplicationId(application->getId());

				return i->pushAndDisplay(guildJoinViewJoinApplicationMenu);
			}
			default:		return i->invalidOption();
			}
		}
	);

	guildJoinApplicationsMenu->setCleanupOperator(DEFINE_EI_CLEANUP_OPERATOR
	{
		getData(i)->setGuildSearchText("");
	});

	/***************************** Guild Creation Applications *****************************/

	denyApplicationMenu->setPrintOperator(
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			auto data = getData(i);
			auto application = GuildUtil::get()->getGuildApplication(data->getGuildApplicationId());

			i->send(" ~~ Deny Guild Application: %s ~~\r\n\r\n", application->getGuildName().c_str());

			i->send("%sR%s) Denial Reason: %s%s%s\r\n", cyn, nrm, yel, data->getApplicationDenialReason().c_str(), nrm);
			i->send("%sS%s) Submit Denial\r\n", cyn, nrm);
			i->send("%sQ%s) Quit (Application Will Not Be Denied)\r\n", cyn, nrm);

			return i->send("\r\nEnter Choice: ");
		}
	);

	denyApplicationMenu->setPreReqOperator(
		[=, this](EditorInterfaceInstance *i) -> std::optional<std::string>
		{
			auto data = getData(i);
			auto application = GuildUtil::get()->getGuildApplication(data->getGuildApplicationId());
			int signatures = GuildUtil::get()->getNumberOfValidGuildApplicationSignatures(application->getId());
			int signaturesRequired = GuildUtil::get()->getNumberOfRequiredSignaturesForNewGuild();
			int levelRequired = guildStaffLevel;

			if(GET_LEVEL(i->ch) < levelRequired)
				return std::string("You must be level ") + MiscUtil::toString(levelRequired) + " or greater to perform this operation.";
			if(!application->getStatus()->getRequiresReview())
				return std::string("This application is not in a status that can be approved. Its status is `") + application->getStatus()->getStandardName() + "`";
			if(signatures < signaturesRequired)
				return std::string("This application only has ") + MiscUtil::toString(signatures) + " signature" + StringUtil::plural(signatures) + " out of " + MiscUtil::toString(signaturesRequired) + ".";
			return std::optional<std::string>();
		}
	);

	denyApplicationMenu->setParseOperator(
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			auto data = getData(i);
			auto application = GuildUtil::get()->getGuildApplication(data->getGuildApplicationId());

			switch(i->firstLetter)
			{
			case 'R':	return i->pushAndDisplay(denyApplicationReasonMenu);
			case 'S':
			{
				if(data->getApplicationDenialReason().empty())
					return i->send("You must first enter a denial reason.\r\n");
				if(application == nullptr || !application->getStatus()->getRequiresReview())
					return leaveStaleMenu(i, "That application is no longer awaiting review.");

				//The applicant is refunded and, if in the game, told why.
				GuildUtil::get()->denyGuildApplication(game->getConnection(), data->getGuildApplicationId(), i->getUserId(), data->getApplicationDenialReason());

				i->send("%s%sThe application has been denied.%s\r\n\r\n", bld, red, nrm);

				return i->popAndDisplay();
			}
			case 'Q':	return i->popAndDisplay();
			default:	return i->invalidOption();
			}
		}
	);

	denyApplicationMenu->setCleanupOperator(
		[=, this](EditorInterfaceInstance *i) -> void
		{
			getData(i)->setApplicationDenialReason("");
		}
	);

	//Deny Signature
	guildApplicationDenySignatureMenu->setPrintOperator(
		[](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			return i->send("Enter the ID of the signature you wish to deny, or 'Q' to quit: ");
		}
	);

	guildApplicationDenySignatureMenu->setParseOperator(
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			if(i->firstLetter == 'Q') return i->popAndDisplay();

			auto data = getData(i);
			int guildApplicationId = data->getGuildApplicationId();
			if(!MiscUtil::isInt(i->input))
				return i->invalidOption();

			int guildApplicationSignatureId = MiscUtil::convert<int>(i->input);
			auto signature = GuildUtil::get()->getGuildApplicationSignature(guildApplicationSignatureId);

			if(signature == nullptr || signature->getGuildApplicationId() != guildApplicationId)
				return i->invalidOption();

			if(!signature->getStatus()->getCanBeDenied())
				return i->send("You cannot deny this signature because its status is `%s`.\r\n", signature->getStatus()->getStandardName().c_str());

			GuildUtil::get()->denyGuildApplicationSignature(game->getConnection(), signature->getId(), i->getUserId());
			i->send("You have denied signature #%d.\r\n\r\n", signature->getId());
			return i->popAndDisplay();
	});

	guildApplicationDenySignatureMenu->setPreReqOperator(
		[=, this](EditorInterfaceInstance *i) -> std::optional<std::string>
		{
			auto data = getData(i);
			auto application = GuildUtil::get()->getGuildApplication(data->getGuildApplicationId());

			if(i->getUserId() != application->getSubmittedByUserId())
				return std::string("You are not authorized to perform that operation.\r\n");
			if(application->getStatus() != GuildApplicationStatus::pending)
				return std::string("You cannot do this because your Guild is in the `") + application->getStatus()->getStandardName() + "` status.\r\n";
			return std::optional<std::string>();
		}
	);

	//Approve Signature
	guildApplicationApproveSignatureMenu->setPrintOperator(
		[](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			return i->send("Enter the ID of the signature you wish to approve, or 'Q' to quit: ");
		}
	);

	guildApplicationApproveSignatureMenu->setParseOperator(
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			if(i->firstLetter == 'Q') return i->popAndDisplay();

			auto data = getData(i);
			int guildApplicationId = data->getGuildApplicationId();
			if(!MiscUtil::isInt(i->input))
				return i->invalidOption();

			int guildApplicationSignatureId = MiscUtil::convert<int>(i->input);
			auto signature = GuildUtil::get()->getGuildApplicationSignature(guildApplicationSignatureId);

			if(signature == nullptr || signature->getGuildApplicationId() != guildApplicationId)
				return i->invalidOption();

			if(!signature->getStatus()->getCanBeApproved())
				return i->send("You cannot approve this signature because its status is `%s`.\r\n", signature->getStatus()->getStandardName().c_str());

			GuildUtil::get()->approveSignature(game->getConnection(), guildApplicationSignatureId, i->getUserId());

			i->send("You have approved signature #%d!\r\n\r\n", signature->getId());

			if(GuildUtil::get()->getNumberOfValidGuildApplicationSignatures(guildApplicationId) >= GuildUtil::get()->getNumberOfRequiredSignaturesForNewGuild())
			{
				auto application = GuildUtil::get()->getGuildApplication(guildApplicationId);

				application->setStatus(GuildApplicationStatus::reviewing);

				GuildUtil::get()->putGuildApplication(game->getConnection(), application);

				//No reviewer exists yet: whichever staff member approves or denies the application is recorded then.
				//Tell the staff who are able to review it that it is waiting.
				MudLog(BRF, guildStaffLevel, TRUE, "The Guild Creation Application `%s` (#%d) from %s has its signatures and is awaiting review.",
					application->getGuildName().c_str(), application->getId(), GET_NAME(i->ch));

				i->send("%s%sYour application has reached the required number of signatures! It will now be reviewed by a staff member.%s\r\n\r\n",
					COLOR_BOLD(i->ch, CL_NORMAL), COLOR_GREEN(i->ch, CL_NORMAL), COLOR_NORMAL(i->ch, CL_NORMAL));
			}

			return i->popAndDisplay();
		}
	);

	guildApplicationApproveSignatureMenu->setPreReqOperator(
		[=, this](EditorInterfaceInstance *i) -> std::optional<std::string>
		{
			auto data = getData(i);
			auto application = GuildUtil::get()->getGuildApplication(data->getGuildApplicationId());

			if(i->getUserId() != application->getSubmittedByUserId())
				return std::string("You are not authorized to perform that operation.\r\n");
			if(application->getStatus() != GuildApplicationStatus::pending)
				return std::string("You cannot do this because your Guild is in the `") + application->getStatus()->getStandardName() + "` status.\r\n";
			return std::optional<std::string>();
		}
	);

	//Guild Creation Application Approval
	guildApplicationApproveMenu->setParseOperator(
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			auto data = getData(i);
			switch(i->firstLetter)
			{
				case 'Y':
				{
					auto application = GuildUtil::get()->getGuildApplication(data->getGuildApplicationId());

					if(application == nullptr || !application->getStatus()->getRequiresReview())
						return leaveStaleMenu(i, "That application is no longer awaiting review.");

					GuildUtil::get()->approveGuildApplication(game->getConnection(), data->getGuildApplicationId(), i->getUserId());
					Guild *guild = GuildUtil::get()->createGuild(game->getConnection(), data->getGuildApplicationId());
					GuildUtil::get()->initNewlyCreatedGuild(game->getConnection(), data->getGuildApplicationId(), guild->getId());

					i->send("The Guild `%s` has been approved.\r\n", guild->getName().c_str());

					return i->popAndDisplay();
				}
				case 'N': return i->popAndDisplay();
			}

			return i->invalidOption();
		}
	);

	guildApplicationApproveMenu->setPrintOperator(
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			auto data = getData(i);
			auto application = GuildUtil::get()->getGuildApplication(data->getGuildApplicationId());
			return i->send("Are you sure that you wish to approve the Guild `%s`? (Y/N): ", application->getGuildName().c_str());
		}
	);

	guildApplicationApproveMenu ->setPreReqOperator(
		[=, this](EditorInterfaceInstance *i) -> std::optional<std::string>
		{
			auto data = getData(i);
			auto application = GuildUtil::get()->getGuildApplication(data->getGuildApplicationId());
			int signatures = GuildUtil::get()->getNumberOfValidGuildApplicationSignatures(application->getId());
			int signaturesRequired = GuildUtil::get()->getNumberOfRequiredSignaturesForNewGuild();
			int levelRequired = guildStaffLevel;

			if(GET_LEVEL(i->ch) < levelRequired)
				return std::string("You must be level ") + MiscUtil::toString(levelRequired) + " or greater to perform this operation.";
			if(!application->getStatus()->getRequiresReview())
				return std::string("This application is not in a status that can be approved. Its status is `") + application->getStatus()->getStandardName() + "`";
			if(signatures < signaturesRequired)
				return std::string("This application only has ") + MiscUtil::toString(signatures) + " signature" + StringUtil::plural(signatures) + " out of " + MiscUtil::toString(signaturesRequired) + ".";
			return std::optional<std::string>();
		}
	);

	auto withdrawGuildApplicationMenu = addConfirmationMenu(
		[=, this](EditorInterfaceInstance *i) -> std::string
		{
			return "Are you sure that you wish to withdraw this application? You will be refunded what you paid for it.";
		},
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			auto application = GuildUtil::get()->getGuildApplication(getData(i)->getGuildApplicationId());

			if(application == nullptr || application->getSubmittedByUserId() != i->getUserId() || application->getStatus()->getApplicationClosed())
				return i->popAndDisplay();

			GuildUtil::get()->withdrawGuildApplication(game->getConnection(), application->getId());

			i->send("%s%sYou have withdrawn your application for the Guild `%s`.%s\r\n\r\n", bld, red, application->getGuildName().c_str(), nrm);

			return i->popAndDisplay();
		}
	);

	guildApplicationViewMenu->setParseOperator(
		[=, this](EditorInterfaceInstance *i)
		{
			auto data = getData(i);
			auto application = GuildUtil::get()->getGuildApplication(data->getGuildApplicationId());

			if(application == nullptr)
				return leaveStaleMenu(i, "That application could not be found.");

			switch(i->firstLetter)
			{
			case 'A':	return i->pushAndDisplay(guildApplicationApproveMenu);
			case 'D':	return i->pushAndDisplay(denyApplicationMenu);
			case 'W':
				if(i->getUserId() != application->getSubmittedByUserId())
					return i->send("Only the player who submitted an application can withdraw it.\r\n\r\n");
				if(application->getStatus()->getApplicationClosed())
					return i->send("This application is already closed. Its status is `%s`.\r\n\r\n", application->getStatus()->getStandardName().c_str());

				return i->pushAndDisplay(withdrawGuildApplicationMenu);
			case 'S':
			{
				if(i->getUserId() == application->getSubmittedByUserId())
					return i->send("You cannot sign an application that you submitted.\r\n\r\n");
				if(!GuildUtil::get()->getUserGuildsByUserId(i->getUserId(), {UserGuildStatus::active}).empty())
					return i->send("You cannot sign a Guild Application because you are already in another Guild.\r\n\r\n");
				if(application->getStatus() != GuildApplicationStatus::pending)
					return i->send("You can only sign an application in the `Pending` status. This application has a status of `%s`.\r\n\r\n", application->getStatus()->getStandardName().c_str());
				if(GET_RACE(i->ch) != application->getSubmittedByUserRace())
					return i->send("You are not of the same race as the creator of this application.\r\n\r\n");
				if(GET_LEVEL(i->ch) < GuildUtil::get()->getMinimumLevelToJoinGuild())
					return i->send("You must be at least level %d to sign a Guild Application.\r\n\r\n", GuildUtil::get()->getMinimumLevelToJoinGuild());
				if(!GuildUtil::get()->getGuildApplications(i->getUserId(), {GuildApplicationStatus::pending, GuildApplicationStatus::reviewing}).empty())
					return i->send("You cannot sign a Guild Application while you have one of your own open.\r\n\r\n");
				if(!GuildUtil::get()->getGuildJoinApplications(i->getUserId(), std::optional<int>(), {GuildJoinApplicationStatus::reviewing}).empty())
					return i->send("You cannot sign a Guild Application while you have a pending application to join a Guild.\r\n\r\n");

				//A signer joins the Guild when it is created, so they may back only one application at a time.
				for(auto signature : GuildUtil::get()->getGuildApplicationSignaturesByUserId(i->getUserId(), {GuildApplicationSignatureStatus::pending, GuildApplicationSignatureStatus::approved}))
				{
					auto signedApplication = GuildUtil::get()->getGuildApplication(signature->getGuildApplicationId());

					if(signedApplication == nullptr || signedApplication->getStatus()->getApplicationClosed())
						continue;
					if(signedApplication->getId() == application->getId())
						return i->send("You have already submitted a signature for this Guild.\r\n\r\n");

					return i->send("You already have a signature on the open application for the Guild `%s`.\r\n\r\n", signedApplication->getGuildName().c_str());
				}

				GuildUtil::get()->submitGuildApplicationSignature(game->getConnection(), i->getUserId(), data->getGuildApplicationId());
				i->send("You have signed your support for the creation of the Guild `%s`.\r\n\r\n", application->getGuildName().c_str());

				GuildUtil::get()->notifyUser(
					application->getSubmittedByUserId(),
					std::string(GET_NAME(i->ch)) + " has signed your application for the Guild `" + application->getGuildName() + "`. Use the GUILDS command to approve the signature."
				);

				return i->print();
			}
			case 'Y':	return i->pushAndDisplay(guildApplicationDenySignatureMenu);
			case 'P':	return i->pushAndDisplay(guildApplicationApproveSignatureMenu);
			case 'R':
			{
				bool hadSignature = false;

				if(application->getStatus() != GuildApplicationStatus::pending)
					return i->send("You cannot remove your signature for this application because its status is `%s`.\r\n\r\n", application->getStatus()->getStandardName().c_str());

				for(auto signature : GuildUtil::get()->getGuildApplicationSignaturesByGuildApplicationId(application->getId()))
				{
					if(signature->getUserId() == i->getUserId() && signature->getStatus()->getCanBeRemovedBySubmitter())
					{
						GuildUtil::get()->removeGuildSignatureByUser(game->getConnection(), signature->getId());
						hadSignature = true;
					}
				}

				if(hadSignature)
					i->send("Your signature for the Guild Application `%s` has been removed.\r\n\r\n", application->getGuildName().c_str());
				else
					i->send("You did not have any signatures that could be removed.\r\n\r\n");

				return i->print();
			}
			case 'Q':	return i->popAndDisplay();
			default:	return i->invalidOption();
			}
		}
	);

	guildApplicationViewMenu->setPrintOperator(
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{

			auto data = getData(i);
			auto application = GuildUtil::get()->getGuildApplication(data->getGuildApplicationId());

			if(application == nullptr)
			{
				MudLog(BRF, MAX(GET_INVIS_LEV(i->ch), LVL_APPR), TRUE, "Could not find guild application in View Guild Application menu. Player: %s, ID: %d", GET_NAME(i->ch), data->getGuildApplicationId());
				return leaveStaleMenu(i, "That application could not be found.");
			}

			auto reviewerPlayerIndex = application->getReviewerUserId() ? CharacterUtil::getPlayerIndexByUserId(application->getReviewerUserId().value()) : nullptr;

			i->send(" ~~ View Guild Application ~~\r\n\r\n"

					"ID           : %s%d%s\r\n"
					"Guild ID     : %s%s%s\r\n"
					"Name         : %s%s%s\r\n"
					"Description  : %s%s%s\r\n"
					"Submitted    : %s%s%s\r\n"
					"Creator      : %s%s%s\r\n"
					"Status       : %s%s%s\r\n"
					"Cost         : %s%s%s\r\n"
					"Signatures   : %s%d%s\r\n"
					"Completed    : %s%s%s\r\n"
					"Reviewed By  : %s%s%s\r\n"
					"Denied Reason: %s%s%s\r\n",
					yel, application->getId(), nrm,
					yel, (!application->getGuildId() ? "<Not Created>" : MiscUtil::toString(application->getGuildId().value())).c_str(), nrm,
					yel, application->getGuildName().c_str(), nrm,
					yel, application->getGuildDescription().c_str(), nrm,
					yel, MiscUtil::formatDateYYYYdmmdddHHcMMcSS(application->getSubmittedDatetime()).c_str(), nrm,
					yel, getPlayerName(application->getSubmittedByUserId()).c_str(), nrm,
					yel, application->getStatus()->getStandardName().c_str(), nrm,
					yel, MiscUtil::toString(application->getCoppersCharged()).c_str(), nrm,
					yel, GuildUtil::get()->getNumberOfValidGuildApplicationSignatures(application->getId()), nrm,
					yel, (application->getCompletedDatetime() ? MiscUtil::formatDateYYYYdmmdddHHcMMcSS(application->getCompletedDatetime().value()).c_str() : ""), nrm,
					yel, (application->getReviewerUserId() ? (reviewerPlayerIndex ? reviewerPlayerIndex->name.c_str() : "<Deleted>") : ""), nrm,
					yel, application->getDeniedReason() ? application->getDeniedReason().value().c_str() : "", nrm
				);

			i->send("\r\n");

			std::vector<GuildApplicationSignature*> signatures = GuildUtil::get()->getGuildApplicationSignaturesByGuildApplicationId(application->getId());

			if(!signatures.empty())
			{
				i->send("The following signatures have been placed in support of this application:\r\n\r\n");

				auto builder = TextTableBuilder(false);

				builder.startRow()
					->put("ID")
					->put("Signer Name")
					->put("Status")
					->put("Created")
					->put("Status Last Modified")
					->put("Last Modified By");

				for(auto signature : signatures)
				{
					builder.startRow()
						->put(signature->getId())
						->put(getPlayerName(signature->getUserId()))
						->put(signature->getStatus()->getStandardName())
						->put(MiscUtil::formatDateYYYYdmmdddHHcMMcSS(signature->getCreatedDatetime()))
						->put(MiscUtil::formatDateYYYYdmmdddHHcMMcSS(signature->getStatusLastModifiedDatetime()))
						->put(getPlayerName(signature->getStatusChangedByUserId()));
				}

				i->send("%s\r\n\r\n", builder.build().c_str());
			}

			bool isSubmitter = i->getUserId() == application->getSubmittedByUserId();
			bool isPending = application->getStatus() == GuildApplicationStatus::pending;

			if(denyApplicationMenu->preReqNoPrint(i))
				i->send("%sD%s) Deny Application\r\n", cyn, nrm);
			if(guildApplicationApproveMenu->preReqNoPrint(i))
				i->send("%sA%s) Approve Application\r\n", cyn, nrm);
			if(guildApplicationApproveSignatureMenu->preReqNoPrint(i))
				i->send("%sP%s) Approve Signature\r\n", cyn, nrm);
			if(guildApplicationDenySignatureMenu->preReqNoPrint(i))
				i->send("%sY%s) Deny Signature\r\n", cyn, nrm);
			if(isSubmitter && !application->getStatus()->getApplicationClosed())
				i->send("%sW%s) Withdraw Application\r\n", cyn, nrm);
			if(!isSubmitter && isPending)
			{
				i->send(
					"%sS%s) Sign Application\r\n"
					"%sR%s) Remove Signature\r\n",
					cyn, nrm,
					cyn, nrm
				);
			}

			i->send(
					"%sQ%s) Quit\r\n\r\n"

					"Enter Option: ",
					cyn, nrm
			);

			return nullptr;
		}
	);

	guildCreationApplicationsMenu->setParseOperator(
		[=, this](EditorInterfaceInstance *i)
		{
			auto data = getData(i);

			switch(i->firstLetter)
			{
				case 'C': return i->pushAndDisplay(guildApplicationCreateMenu);
				case 'Q': return i->popAndDisplay();
			}

			if(!MiscUtil::isInt(i->input))
				return i->invalidOption();

			int guildApplicationId = MiscUtil::convert<int>(i->input);
			auto application = GuildUtil::get()->getGuildApplication(guildApplicationId);

			//Open applications can be seen by everyone. Closed ones only by the player who submitted them, and by staff.
			if(application == nullptr)
				return i->invalidOption();
			if(application->getStatus()->getApplicationClosed() && application->getSubmittedByUserId() != i->getUserId() && !isGuildStaff(i))
				return i->invalidOption();

			data->setGuildApplicationId(guildApplicationId);
			return i->pushAndDisplay(guildApplicationViewMenu);
		}
	);
	guildCreationApplicationsMenu->setPrintOperator(
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			i->send(" ~~ Guild Create Applications ~~\r\n\r\n");

			TextTableBuilder builder;

			builder.startRow()
				->put("ID")
				->put("Guild Name")
				->put("Time")
				->put("Creator")
				->put("Signatures")
				->put("Status");

			for(auto application : GuildUtil::get()->getGuildApplications(std::optional<int>(), {GuildApplicationStatus::pending, GuildApplicationStatus::reviewing}))
			{
				int signatures = GuildUtil::get()->getNumberOfValidGuildApplicationSignatures(application->getId());

				builder.startRow()
					->put(cyn)->append(application->getId())->append(nrm)
					->put(application->getGuildName())
					->put(MiscUtil::formatDateYYYYdmmdddHHcMMcSS(application->getSubmittedDatetime()))
					->put(getPlayerName(application->getSubmittedByUserId()))
					->put(signatures)->append("/")->append(GuildUtil::get()->getNumberOfRequiredSignaturesForNewGuild())
					->put(application->getStatus()->getStandardName().c_str());
			}

			i->send("%s\r\n\r\n", builder.build().c_str());

			//The player's own applications that are finished, so that they can see how each one ended and why.
			std::vector<GuildApplication *> closedApplications;

			for(auto application : GuildUtil::get()->getGuildApplications(i->getUserId()))
			{
				if(application->getStatus()->getApplicationClosed())
					closedApplications.push_back(application);
			}

			if(!closedApplications.empty())
			{
				i->send("Your earlier applications:\r\n\r\n");

				TextTableBuilder closedBuilder;

				closedBuilder.startRow()
					->put("ID")
					->put("Guild Name")
					->put("Time")
					->put("Status")
					->put("Denied Reason");

				for(auto application : closedApplications)
				{
					closedBuilder.startRow()
						->put(cyn)->append(application->getId())->append(nrm)
						->put(application->getGuildName())
						->put(MiscUtil::formatDateYYYYdmmdddHHcMMcSS(application->getSubmittedDatetime()))
						->put(application->getStatus()->getStandardName())
						->put(StringUtil::truncateWithEllipses(application->getDeniedReason() ? application->getDeniedReason().value() : std::string(), 40));
				}

				i->send("%s\r\n\r\n", closedBuilder.build().c_str());
			}

			i->send("%sC%s) Create Guild Application\r\n"
					"%sQ%s) Quit\r\n\r\n"
					"Enter an option or application ID from above:\r\n",
					cyn, nrm,
					cyn, nrm);

			return nullptr;
		}
	);

	/***************************** Main Menu *****************************/

	mainMenu->setParseOperator(
		[=, this](EditorInterfaceInstance *i)
		{
			switch(i->firstLetter)
			{
			case 'C':	return i->pushAndDisplay(guildCreationApplicationsMenu);
			case 'J':	return i->pushAndDisplay(guildJoinApplicationsMenu);
			case 'S':
				//Ask for the name on top of the list of Guilds, so that the answer leads straight to the matches.
				i->push(guildJoinApplicationsMenu);
				return i->pushAndDisplay(searchGuildsMenu);
			case 'M':
			{
				auto guild = GuildUtil::get()->getActiveGuildByUserId(i->getUserId());

				if(guild == nullptr)
					return i->send("You must first join a Guild!\r\n\r\n");

				getData(i)->setGuildId(guild->getId());

				return i->pushAndDisplay(manageGuildMenu);
			}
			case 'A':
				if(!isGuildStaff(i))
					return i->invalidOption();

				return i->pushAndDisplay(administerGuildsMenu);
			case 'Q':	return i->terminate();
			default:	return i->invalidOption();
			}
		}
	);

	mainMenu->setPrintOperator(
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			i->ch->send(" ~~ Guild Manager ~~\r\n\r\n");

			i->ch->send(
				"%sC%s) Guild Creation Applications\r\n"
				"%sJ%s) Guild Join Applications\r\n"
				"%sS%s) Search Guilds\r\n"
				"%sM%s) Manage Your Guild\r\n",
				cyn, nrm,
				cyn, nrm,
				cyn, nrm,
				cyn, nrm
			);

			if(isGuildStaff(i))
				i->ch->send("%sA%s) Administer Guilds\r\n", cyn, nrm);

			i->ch->send("\r\n%sQ%s) Exit\r\n", cyn, nrm);

			return nullptr;
		}
	);


	/***************************** New Guild Application *****************************/

	guildApplicationCreateMenu->setPreReqOperator(
		[=, this](EditorInterfaceInstance *i) -> std::optional<std::string>
		{
			if(GET_LEVEL(i->ch) < GuildUtil::get()->getMinimumLevelToSubmitGuildApplication())
				return std::string("You must be at least level ") + MiscUtil::toString(GuildUtil::get()->getMinimumLevelToSubmitGuildApplication()) + " to submit a guild application.";
			if(i->ch->points.gold < GuildUtil::get()->getCoppersToCreateNewGuild())
				return std::string("Creating a new Guild costs ") + MiscUtil::toString(GuildUtil::get()->getCoppersToCreateNewGuild()) + std::string(" coppers.");
			if(!GuildUtil::get()->getActiveUserGuildsByUserId(i->getUserId()).empty())
				return std::string("You are already in a guild!");
			if(GuildUtil::get()->findGuildApplication([=, this](GuildApplication *a) -> bool {
				return (a->getStatus() == GuildApplicationStatus::pending || a->getStatus() == GuildApplicationStatus::reviewing) && a->getSubmittedByUserId() == i->ch->getUserId();
			}) != nullptr)
				return std::string("You have another guild application that is currently pending.");

			//Check for signature for an open Guild Application.
			for(auto signature : GuildUtil::get()->getGuildApplicationSignaturesByUserId(i->getUserId(), {GuildApplicationSignatureStatus::pending, GuildApplicationSignatureStatus::approved}))
			{
				auto application = GuildUtil::get()->getGuildApplication(signature->getGuildApplicationId());

				if(application != nullptr && !application->getStatus()->getApplicationClosed())
					return std::string("You have an application signature open for the Guild `") + application->getGuildName() +"`, which has a status of `" + application->getStatus()->getStandardName() + "`.";
			}

			if(!GuildUtil::get()->getGuildJoinApplications(i->getUserId(), std::optional<int>(), {GuildJoinApplicationStatus::reviewing}).empty())
				return std::string("You have a pending application to join a Guild. Remove it before applying to create one.");

			return std::optional<std::string>();
		}
	);

	guildApplicationCreateMenu->setCleanupOperator(
		[=, this](EditorInterfaceInstance *i) -> void
		{
			auto data = getData(i);
			data->setNewGuildName("");
			data->setNewGuildDescription("");
		}
	);

	guildApplicationCreateMenu->setPrintOperator(
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			auto data = getData(i);

			i->send(
				"%sN%s) Name of Guild: %s\r\n"
				"%sD%s) Description: %s\r\n"
				"%sS%s) Submit Application\r\n"
				"%sQ%s) Exit\r\n",
				cyn, nrm, data->getNewGuildName().c_str(),
				cyn, nrm, data->getNewGuildDescription().c_str(),
				cyn, nrm,
				cyn, nrm
			);

			return nullptr;
		}
	);

	guildApplicationCreateMenu->setParseOperator(
		[=, this](EditorInterfaceInstance *i) -> EditorInterfaceMenu*
		{
			auto data = getData(i);
			switch(i->firstLetter)
			{
			case 'N':	return i->pushAndDisplay(newGuildNameMenu);
			case 'D':	return i->pushAndDisplay(newGuildDescriptionMenu);
			case 'S':
				if(data->getNewGuildDescription().empty() || data->getNewGuildName().empty())
					return i->send("Both the guild name and guild description must first be set.\r\n");
				if(i->ch->points.gold < GuildUtil::get()->getCoppersToCreateNewGuild())
					return i->send("Creating a new Guild costs %d coppers.\r\n", GuildUtil::get()->getCoppersToCreateNewGuild());
				if(GuildUtil::get()->isGuildNameTaken(data->getNewGuildName()))
					return i->send("There is already a Guild, or an open application for a Guild, with that name.\r\n");

				//Submit application & charge the player the required gold.
				GuildUtil::get()->submitGuildApplication(game->getConnection(), i->ch->getUserId(), GET_RACE(i->ch), data->getNewGuildName(), data->getNewGuildDescription(), GuildUtil::get()->getCoppersToCreateNewGuild());
				i->ch->points.gold -= GuildUtil::get()->getCoppersToCreateNewGuild();

				i->send("Congratulations! An application for the Guild `%s` has been submitted!\r\n\r\n", data->getNewGuildName().c_str());

				return i->popAndDisplay();
			case 'Q':	return i->popAndDisplay();
			default:	return i->invalidOption();
			}

			return nullptr;
		}
	);
}
