/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

class History;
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

[[nodiscard]] bool CanSendReadReceiptManually(not_null<History*> history);
void SendReadReceiptManually(not_null<History*> history);

} // namespace Data
