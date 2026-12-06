/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "data/data_forced_notify.h"

#include "data/data_marsgram.h"
#include "data/data_peer.h"
#include "main/main_session.h"
#include "storage/storage_account.h"

namespace Data {
namespace {

constexpr auto kPeersPref = "forced_notify_peers"_cs;

class ForcedNotifyState final {
public:
	explicit ForcedNotifyState(not_null<Main::Session*> session);

	[[nodiscard]] const std::vector<PeerId> &peers() const;
	[[nodiscard]] bool has(PeerId peerId) const;
	void set(PeerId peerId, bool forced);
	[[nodiscard]] rpl::producer<> changes() const;

private:
	const not_null<Main::Session*> _session;
	std::vector<PeerId> _peers;
	rpl::event_stream<> _changes;

};

[[nodiscard]] QByteArray SerializePeers(const std::vector<PeerId> &list) {
	auto result = QByteArray();
	if (list.empty()) {
		return result;
	}
	auto stream = QDataStream(&result, QIODevice::WriteOnly);
	stream.setVersion(QDataStream::Qt_5_1);
	stream << quint32(list.size());
	for (const auto &peerId : list) {
		stream << SerializePeerId(peerId);
	}
	return result;
}

[[nodiscard]] std::vector<PeerId> DeserializePeers(
		const QByteArray &serialized) {
	if (serialized.isEmpty()) {
		return {};
	}
	auto stream = QDataStream(serialized);
	stream.setVersion(QDataStream::Qt_5_1);
	auto count = quint32();
	stream >> count;
	if (stream.status() != QDataStream::Ok) {
		return {};
	}
	auto result = std::vector<PeerId>();
	result.reserve(count);
	for (auto i = quint32(); i != count; ++i) {
		auto serializedPeerId = quint64();
		stream >> serializedPeerId;
		if (stream.status() != QDataStream::Ok) {
			return {};
		}
		result.push_back(DeserializePeerId(serializedPeerId));
	}
	return result;
}

[[nodiscard]] ForcedNotifyState &LookupForcedNotify(
		not_null<Main::Session*> session) {
	static auto states = base::flat_map<
		not_null<Main::Session*>,
		std::unique_ptr<ForcedNotifyState>>();
	auto i = states.find(session);
	if (i == end(states)) {
		i = states.emplace(
			session,
			std::make_unique<ForcedNotifyState>(session)).first;
		session->lifetime().add([=] {
			states.remove(session);
		});
	}
	return *i->second;
}

ForcedNotifyState::ForcedNotifyState(not_null<Main::Session*> session)
: _session(session)
, _peers(DeserializePeers(
	session->local().readPref<QByteArray>(kPeersPref))) {
}

const std::vector<PeerId> &ForcedNotifyState::peers() const {
	return _peers;
}

bool ForcedNotifyState::has(PeerId peerId) const {
	return ranges::contains(_peers, peerId);
}

void ForcedNotifyState::set(PeerId peerId, bool forced) {
	const auto i = ranges::find(_peers, peerId);
	if (forced == (i != end(_peers))) {
		return;
	} else if (forced) {
		_peers.push_back(peerId);
	} else {
		_peers.erase(i);
	}
	_session->local().writePref<QByteArray>(
		kPeersPref,
		SerializePeers(_peers));
	_changes.fire({});
}

rpl::producer<> ForcedNotifyState::changes() const {
	return _changes.events();
}

} // namespace

const std::vector<PeerId> &ForcedNotifyPeers(
		not_null<Main::Session*> session) {
	return LookupForcedNotify(session).peers();
}

rpl::producer<> ForcedNotifyPeersChanged(not_null<Main::Session*> session) {
	return LookupForcedNotify(session).changes();
}

bool ForcedNotifyHasPeer(not_null<PeerData*> peer) {
	return LookupForcedNotify(&peer->session()).has(peer->id);
}

void SetForcedNotifyPeer(not_null<PeerData*> peer, bool forced) {
	LookupForcedNotify(&peer->session()).set(peer->id, forced);
}

bool ForcedNotifyFor(not_null<PeerData*> peer) {
	const auto session = &peer->session();
	return MarsgramFeatureEnabled(session, MarsgramFeature::ForcedNotify)
		&& LookupForcedNotify(session).has(peer->id);
}

bool ForcedNotifySoundFor(not_null<PeerData*> peer) {
	return ForcedNotifyFor(peer)
		&& MarsgramFeatureEnabled(
			&peer->session(),
			MarsgramFeature::ForcedNotifySound);
}

} // namespace Data
