/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

class PeerData;

namespace Main {
class Session;
} // namespace Main

namespace Data {

[[nodiscard]] const std::vector<PeerId> &ForcedNotifyPeers(
	not_null<Main::Session*> session);
[[nodiscard]] rpl::producer<> ForcedNotifyPeersChanged(
	not_null<Main::Session*> session);
[[nodiscard]] bool ForcedNotifyHasPeer(not_null<PeerData*> peer);
void SetForcedNotifyPeer(not_null<PeerData*> peer, bool forced);

[[nodiscard]] bool ForcedNotifyFor(not_null<PeerData*> peer);
[[nodiscard]] bool ForcedNotifySoundFor(not_null<PeerData*> peer);

} // namespace Data
