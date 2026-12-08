/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "dialogs/dialogs_entry.h"
#include "ui/userpic_view.h"

class History;

namespace Main {
class Session;
} // namespace Main

namespace Data {

class ForeignChat final : public Dialogs::Entry {
public:
	ForeignChat(
		not_null<Session*> owner,
		not_null<History*> history,
		TimeId added);
	~ForeignChat();

	[[nodiscard]] not_null<History*> history() const {
		return _history;
	}
	[[nodiscard]] Ui::PeerUserpicView &accountUserpicView() const {
		return _accountUserpic;
	}

	void setShown(bool shown);
	void sync();

	int fixedOnTopIndex() const override;
	bool shouldBeInChatList() const override;
	Dialogs::UnreadState chatListUnreadState() const override;
	Dialogs::BadgesState chatListBadgesState() const override;
	HistoryItem *chatListMessage() const override;
	bool chatListMessageKnown() const override;
	const QString &chatListName() const override;
	const QString &chatListNameSortKey() const override;
	int chatListNameVersion() const override;
	const base::flat_set<QString> &chatListNameWords() const override;
	const base::flat_set<QChar> &chatListFirstLetters() const override;
	void chatListPreloadData() override;
	void paintUserpic(
		Painter &p,
		Ui::PeerUserpicView &view,
		const Dialogs::Ui::PaintContext &context) const override;

private:
	[[nodiscard]] TimeId computeTimeId() const;

	const not_null<History*> _history;
	const TimeId _added = 0;
	Dialogs::UnreadState _unreadState;
	mutable Ui::PeerUserpicView _accountUserpic;
	bool _shown = false;

};

void StartForeignChats(not_null<Main::Session*> session);

[[nodiscard]] std::vector<not_null<Main::Session*>> ForeignChatTargets(
	not_null<Main::Session*> source);
[[nodiscard]] bool HasForeignChat(
	not_null<Main::Session*> target,
	not_null<History*> history);
void AddForeignChat(
	not_null<Main::Session*> target,
	not_null<History*> history);
void RemoveForeignChat(not_null<ForeignChat*> chat);
[[nodiscard]] ForeignChat *LookupForeignChat(
	not_null<Main::Session*> target,
	not_null<History*> history);

[[nodiscard]] bool ForeignChatInFilter(
	not_null<const ForeignChat*> chat,
	FilterId filterId);
void SetForeignChatInFilter(
	not_null<ForeignChat*> chat,
	FilterId filterId,
	bool in);
[[nodiscard]] bool ForeignChatCanPin(
	not_null<const ForeignChat*> chat,
	FilterId filterId);
void SetForeignChatPinned(
	not_null<ForeignChat*> chat,
	FilterId filterId,
	bool pinned);
void ReapplyForeignChatsPinned(
	not_null<Main::Session*> session,
	FilterId filterId);

} // namespace Data
