/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

class History;
class HistoryItem;
class PeerData;

namespace Main {
class Session;
} // namespace Main

namespace Data {

class Thread;

[[nodiscard]] bool GhostReadEnabled(not_null<Main::Session*> session);
void SetGhostReadEnabled(not_null<Main::Session*> session, bool enabled);

[[nodiscard]] bool GhostReadOnAction(not_null<Main::Session*> session);
void SetGhostReadOnAction(not_null<Main::Session*> session, bool enabled);

[[nodiscard]] std::vector<PeerId> GhostReadExceptions(
	not_null<Main::Session*> session);
void SetGhostReadExceptions(
	not_null<Main::Session*> session,
	const std::vector<PeerId> &peers);

[[nodiscard]] bool ShouldSendReadReceipt(not_null<PeerData*> peer);

void SendReadReceiptOnAction(not_null<Thread*> thread);

struct GhostReadSnapshot {
	MsgId till = 0;
	int unread = 0;
	bool valid = false;
};
[[nodiscard]] GhostReadSnapshot GhostReadBeforeLocalRead(
	not_null<History*> history);
void GhostReadAfterLocalRead(
	not_null<History*> history,
	const GhostReadSnapshot &before);
void GhostReadApplyToDialog(
	not_null<History*> history,
	int &unreadCount,
	MsgId &readTillId);
void GhostReadServerRead(
	not_null<History*> history,
	MsgId tillId,
	std::optional<int> stillUnread);
void GhostReadForgetLocal(not_null<History*> history, MsgId tillId);

enum class GhostReadContent {
	Mentions,
	Reactions,
};
void GhostReadContentsLocally(not_null<HistoryItem*> item);
[[nodiscard]] bool GhostReadMediaLocal(not_null<const HistoryItem*> item);
[[nodiscard]] bool GhostReadReactionsLocal(
	not_null<History*> history,
	MsgId msgId,
	const MTPMessageReactions *reactions);
[[nodiscard]] int GhostReadApplyToCount(
	not_null<Thread*> thread,
	GhostReadContent content,
	int count);
[[nodiscard]] int GhostReadApplySlice(
	not_null<Thread*> thread,
	GhostReadContent content,
	const base::flat_set<MsgId> &ids,
	MsgId afterId,
	MsgId tillId);
void GhostReadContentsServerRead(
	not_null<Main::Session*> session,
	PeerId channelId,
	const QVector<MTPint> &ids);

[[nodiscard]] bool CanSendReadReceiptManually(not_null<History*> history);
void SendReadReceiptManually(not_null<History*> history);

} // namespace Data
