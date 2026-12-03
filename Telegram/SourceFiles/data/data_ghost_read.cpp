/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "data/data_ghost_read.h"

#include "apiwrap.h"
#include "data/data_channel.h"
#include "data/data_forum_topic.h"
#include "data/data_histories.h"
#include "data/data_peer.h"
#include "data/data_replies_list.h"
#include "data/data_saved_sublist.h"
#include "data/data_session.h"
#include "data/data_thread.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_session.h"
#include "storage/storage_account.h"

namespace Data {
namespace {

constexpr auto kEnabledPref = "ghost_read_enabled"_cs;
constexpr auto kOnActionPref = "ghost_read_on_action"_cs;
constexpr auto kExceptionsPref = "ghost_read_exceptions"_cs;

[[nodiscard]] QByteArray SerializeExceptions(const std::vector<PeerId> &list) {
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

[[nodiscard]] std::vector<PeerId> DeserializeExceptions(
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

void SendHistoryReadRequest(not_null<History*> history, MsgId tillId) {
	const auto peer = history->peer;
	const auto session = &peer->session();
	const auto api = &session->api();
	if (const auto channel = peer->asChannel()) {
		api->request(MTPchannels_ReadHistory(
			channel->inputChannel(),
			MTP_int(tillId)
		)).send();
	} else {
		api->request(MTPmessages_ReadHistory(
			peer->input(),
			MTP_int(tillId)
		)).done([=](const MTPmessages_AffectedMessages &result) {
			session->api().applyAffectedMessages(peer, result);
		}).send();
	}
}

} // namespace

bool GhostReadEnabled(not_null<Main::Session*> session) {
	return session->local().readPref<bool>(kEnabledPref);
}

void SetGhostReadEnabled(not_null<Main::Session*> session, bool enabled) {
	session->local().writePref<bool>(kEnabledPref, enabled);
}

bool GhostReadOnAction(not_null<Main::Session*> session) {
	return session->local().readPref<bool>(kOnActionPref);
}

void SetGhostReadOnAction(not_null<Main::Session*> session, bool enabled) {
	session->local().writePref<bool>(kOnActionPref, enabled);
}

std::vector<PeerId> GhostReadExceptions(not_null<Main::Session*> session) {
	return DeserializeExceptions(
		session->local().readPref<QByteArray>(kExceptionsPref));
}

void SetGhostReadExceptions(
		not_null<Main::Session*> session,
		const std::vector<PeerId> &peers) {
	session->local().writePref<QByteArray>(
		kExceptionsPref,
		SerializeExceptions(peers));
}

bool ShouldSendReadReceipt(not_null<PeerData*> peer) {
	const auto session = &peer->session();
	return !GhostReadEnabled(session)
		|| ranges::contains(GhostReadExceptions(session), peer->id);
}

void SendReadReceiptOnAction(not_null<Thread*> thread) {
	const auto peer = thread->peer();
	const auto session = &peer->session();
	if (ShouldSendReadReceipt(peer) || !GhostReadOnAction(session)) {
		return;
	}
	const auto api = &session->api();
	if (const auto topic = thread->asTopic()) {
		const auto tillId = topic->replies()->computeInboxReadTillFull();
		if (!IsServerMsgId(tillId)) {
			return;
		}
		api->request(MTPmessages_ReadDiscussion(
			peer->input(),
			MTP_int(topic->rootId()),
			MTP_int(tillId)
		)).send();
	} else if (const auto sublist = thread->asSublist()) {
		const auto parentChat = sublist->parentChat();
		const auto tillId = sublist->computeInboxReadTillFull();
		if (!parentChat || !IsServerMsgId(tillId)) {
			return;
		}
		api->request(MTPmessages_ReadSavedHistory(
			parentChat->input(),
			sublist->sublistPeer()->input(),
			MTP_int(tillId)
		)).send();
	} else if (const auto history = thread->asHistory()) {
		const auto tillId = history->inboxReadTillId();
		if (IsServerMsgId(tillId)) {
			SendHistoryReadRequest(history, tillId);
		}
	}
}

bool CanSendReadReceiptManually(not_null<History*> history) {
	return !ShouldSendReadReceipt(history->peer)
		&& history->lastServerMessageKnown()
		&& (history->lastServerMessage() != nullptr);
}

void SendReadReceiptManually(not_null<History*> history) {
	if (!CanSendReadReceiptManually(history)) {
		return;
	}
	const auto last = history->lastServerMessage();
	const auto tillId = std::max(history->inboxReadTillId(), last->id);
	if (!IsServerMsgId(tillId)) {
		return;
	}
	history->owner().histories().readInboxTill(history, tillId);
	SendHistoryReadRequest(history, tillId);
}

} // namespace Data
