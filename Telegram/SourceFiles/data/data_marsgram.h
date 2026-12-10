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

enum class MarsgramFeature : uchar {
	AiTranslate,
	RecentChatsBar,
	RecentChatsBadges,
	JumpToStart,
	FoldersUserpic,
	ForcedNotify,
	ForcedNotifySound,
	InstantForward,
	ForwardsCount,
	ProfileId,
	HoverPreview,
	MultiChat,
	LastseenSeconds,
	ForeignChats,
	RatingUsd,
	CollectiblePrices,
	StickerConfirmPreview,
	GifConfirmPreview,

	kCount,
};

[[nodiscard]] bool MarsgramFeatureEnabled(
	not_null<Main::Session*> session,
	MarsgramFeature feature);
void SetMarsgramFeatureEnabled(
	not_null<Main::Session*> session,
	MarsgramFeature feature,
	bool enabled);
[[nodiscard]] rpl::producer<bool> MarsgramFeatureValue(
	not_null<Main::Session*> session,
	MarsgramFeature feature);

[[nodiscard]] std::vector<PeerId> RecentChatsPinned(
	not_null<Main::Session*> session);
void SetRecentChatsPinned(
	not_null<Main::Session*> session,
	const std::vector<PeerId> &list);
[[nodiscard]] std::vector<PeerId> RecentChatsHidden(
	not_null<Main::Session*> session);
void SetRecentChatsHidden(
	not_null<Main::Session*> session,
	const std::vector<PeerId> &list);
[[nodiscard]] std::optional<std::vector<PeerId>> RecentChatsHistory(
	not_null<Main::Session*> session);
void SetRecentChatsHistory(
	not_null<Main::Session*> session,
	const std::vector<PeerId> &list);
void PushRecentChat(not_null<PeerData*> peer);
[[nodiscard]] rpl::producer<not_null<PeerData*>> RecentChatPushed(
	not_null<Main::Session*> session);

inline constexpr auto kRecentChatsPhotoSizeMin = 28;
inline constexpr auto kRecentChatsPhotoSizeMax = 42;
inline constexpr auto kRecentChatsPhotoSizeDefault = 35;

[[nodiscard]] int RecentChatsPhotoSize(not_null<Main::Session*> session);
void SetRecentChatsPhotoSize(not_null<Main::Session*> session, int size);
[[nodiscard]] rpl::producer<int> RecentChatsPhotoSizeValue(
	not_null<Main::Session*> session);

} // namespace Data
