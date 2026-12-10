/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "data/data_marsgram.h"

#include "data/data_peer.h"
#include "main/main_session.h"
#include "storage/storage_account.h"

namespace Data {
namespace {

constexpr auto kFeaturesCount = int(MarsgramFeature::kCount);
constexpr auto kRecentPinnedPref = "marsgram_recent_pinned"_cs;
constexpr auto kRecentHiddenPref = "marsgram_recent_hidden"_cs;
constexpr auto kRecentHistoryPref = "marsgram_recent_history"_cs;
constexpr auto kRecentPhotoSizePref = "marsgram_recent_photo_size"_cs;

class MarsgramState final {
public:
	explicit MarsgramState(not_null<Main::Session*> session);

	[[nodiscard]] bool enabled(MarsgramFeature feature) const;
	void setEnabled(MarsgramFeature feature, bool enabled);
	[[nodiscard]] rpl::producer<bool> value(MarsgramFeature feature) const;

	[[nodiscard]] int recentPhotoSize() const;
	void setRecentPhotoSize(int size);
	[[nodiscard]] rpl::producer<int> recentPhotoSizeValue() const;

	void pushRecentChat(not_null<PeerData*> peer);
	[[nodiscard]] rpl::producer<not_null<PeerData*>> recentChatPushed() const;

private:
	const not_null<Main::Session*> _session;
	std::array<rpl::variable<bool>, kFeaturesCount> _values;
	rpl::variable<int> _recentPhotoSize = kRecentChatsPhotoSizeDefault;
	rpl::event_stream<not_null<PeerData*>> _recentChatPushed;

};

[[nodiscard]] std::string_view PrefKey(MarsgramFeature feature) {
	switch (feature) {
	case MarsgramFeature::AiTranslate: return "marsgram_ai_translate";
	case MarsgramFeature::RecentChatsBar: return "marsgram_recent_chats";
	case MarsgramFeature::RecentChatsBadges:
		return "marsgram_recent_badges";
	case MarsgramFeature::JumpToStart: return "marsgram_jump_to_start";
	case MarsgramFeature::FoldersUserpic:
		return "marsgram_folders_userpic";
	case MarsgramFeature::ForcedNotify: return "marsgram_forced_notify";
	case MarsgramFeature::ForcedNotifySound:
		return "marsgram_forced_notify_sound";
	case MarsgramFeature::InstantForward:
		return "marsgram_instant_forward";
	case MarsgramFeature::ForwardsCount:
		return "marsgram_forwards_count";
	case MarsgramFeature::ProfileId: return "marsgram_profile_id";
	case MarsgramFeature::HoverPreview: return "marsgram_hover_preview";
	case MarsgramFeature::MultiChat: return "marsgram_multi_chat";
	case MarsgramFeature::LastseenSeconds:
		return "marsgram_lastseen_seconds";
	case MarsgramFeature::ForeignChats: return "marsgram_foreign_chats";
	case MarsgramFeature::RatingUsd: return "marsgram_rating_usd";
	case MarsgramFeature::CollectiblePrices:
		return "marsgram_collectible_prices";
	case MarsgramFeature::StickerConfirmPreview:
		return "marsgram_sticker_confirm_preview";
	case MarsgramFeature::GifConfirmPreview:
		return "marsgram_gif_confirm_preview";
	case MarsgramFeature::kCount: break;
	}
	Unexpected("Feature in Data::PrefKey.");
}

[[nodiscard]] bool EnabledByDefault(MarsgramFeature feature) {
	return (feature != MarsgramFeature::ForcedNotifySound)
		&& (feature != MarsgramFeature::StickerConfirmPreview)
		&& (feature != MarsgramFeature::GifConfirmPreview);
}

[[nodiscard]] int ClampRecentPhotoSize(int size) {
	return std::clamp(
		size,
		kRecentChatsPhotoSizeMin,
		kRecentChatsPhotoSizeMax);
}

[[nodiscard]] int FeatureIndex(MarsgramFeature feature) {
	const auto result = int(feature);

	Ensures(result >= 0 && result < kFeaturesCount);
	return result;
}

[[nodiscard]] MarsgramState &LookupMarsgram(
		not_null<Main::Session*> session) {
	static auto states = base::flat_map<
		not_null<Main::Session*>,
		std::unique_ptr<MarsgramState>>();
	auto i = states.find(session);
	if (i == end(states)) {
		i = states.emplace(
			session,
			std::make_unique<MarsgramState>(session)).first;
		session->lifetime().add([=] {
			states.remove(session);
		});
	}
	return *i->second;
}

MarsgramState::MarsgramState(not_null<Main::Session*> session)
: _session(session) {
	for (auto i = 0; i != kFeaturesCount; ++i) {
		const auto feature = MarsgramFeature(i);
		_values[i] = session->local().readPref<bool>(
			PrefKey(feature),
			EnabledByDefault(feature));
	}
	const auto size = session->local().readPref<QByteArray>(
		kRecentPhotoSizePref);
	if (!size.isEmpty()) {
		_recentPhotoSize = ClampRecentPhotoSize(size.toInt());
	}
}

bool MarsgramState::enabled(MarsgramFeature feature) const {
	return _values[FeatureIndex(feature)].current();
}

void MarsgramState::setEnabled(MarsgramFeature feature, bool enabled) {
	auto &value = _values[FeatureIndex(feature)];
	if (value.current() == enabled) {
		return;
	}
	_session->local().writePref<bool>(PrefKey(feature), enabled);
	value = enabled;
}

rpl::producer<bool> MarsgramState::value(MarsgramFeature feature) const {
	return _values[FeatureIndex(feature)].value();
}

int MarsgramState::recentPhotoSize() const {
	return _recentPhotoSize.current();
}

void MarsgramState::setRecentPhotoSize(int size) {
	size = ClampRecentPhotoSize(size);
	if (_recentPhotoSize.current() == size) {
		return;
	}
	_session->local().writePref<QByteArray>(
		kRecentPhotoSizePref,
		QByteArray::number(size));
	_recentPhotoSize = size;
}

rpl::producer<int> MarsgramState::recentPhotoSizeValue() const {
	return _recentPhotoSize.value();
}

void MarsgramState::pushRecentChat(not_null<PeerData*> peer) {
	_recentChatPushed.fire_copy(peer);
}

auto MarsgramState::recentChatPushed() const
-> rpl::producer<not_null<PeerData*>> {
	return _recentChatPushed.events();
}

[[nodiscard]] QByteArray SerializePeerIds(
		const std::vector<PeerId> &list,
		bool writeEmpty = false) {
	auto result = QByteArray();
	if (list.empty() && !writeEmpty) {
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

[[nodiscard]] std::vector<PeerId> DeserializePeerIds(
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

} // namespace

bool MarsgramFeatureEnabled(
		not_null<Main::Session*> session,
		MarsgramFeature feature) {
	return LookupMarsgram(session).enabled(feature);
}

void SetMarsgramFeatureEnabled(
		not_null<Main::Session*> session,
		MarsgramFeature feature,
		bool enabled) {
	LookupMarsgram(session).setEnabled(feature, enabled);
}

rpl::producer<bool> MarsgramFeatureValue(
		not_null<Main::Session*> session,
		MarsgramFeature feature) {
	return LookupMarsgram(session).value(feature);
}

std::vector<PeerId> RecentChatsPinned(not_null<Main::Session*> session) {
	return DeserializePeerIds(
		session->local().readPref<QByteArray>(kRecentPinnedPref));
}

void SetRecentChatsPinned(
		not_null<Main::Session*> session,
		const std::vector<PeerId> &list) {
	session->local().writePref<QByteArray>(
		kRecentPinnedPref,
		SerializePeerIds(list));
}

std::vector<PeerId> RecentChatsHidden(not_null<Main::Session*> session) {
	return DeserializePeerIds(
		session->local().readPref<QByteArray>(kRecentHiddenPref));
}

void SetRecentChatsHidden(
		not_null<Main::Session*> session,
		const std::vector<PeerId> &list) {
	session->local().writePref<QByteArray>(
		kRecentHiddenPref,
		SerializePeerIds(list));
}

std::optional<std::vector<PeerId>> RecentChatsHistory(
		not_null<Main::Session*> session) {
	const auto raw = session->local().readPref<QByteArray>(
		kRecentHistoryPref);
	if (raw.isEmpty()) {
		return std::nullopt;
	}
	return DeserializePeerIds(raw);
}

void SetRecentChatsHistory(
		not_null<Main::Session*> session,
		const std::vector<PeerId> &list) {
	session->local().writePref<QByteArray>(
		kRecentHistoryPref,
		SerializePeerIds(list, true));
}

void PushRecentChat(not_null<PeerData*> peer) {
	LookupMarsgram(&peer->session()).pushRecentChat(peer);
}

rpl::producer<not_null<PeerData*>> RecentChatPushed(
		not_null<Main::Session*> session) {
	return LookupMarsgram(session).recentChatPushed();
}

int RecentChatsPhotoSize(not_null<Main::Session*> session) {
	return LookupMarsgram(session).recentPhotoSize();
}

void SetRecentChatsPhotoSize(not_null<Main::Session*> session, int size) {
	LookupMarsgram(session).setRecentPhotoSize(size);
}

rpl::producer<int> RecentChatsPhotoSizeValue(
		not_null<Main::Session*> session) {
	return LookupMarsgram(session).recentPhotoSizeValue();
}

} // namespace Data
