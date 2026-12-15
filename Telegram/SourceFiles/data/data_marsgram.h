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
	FavoritesBar,
	RecentBottom,
	RecentNames,
	RecentExcludeFavorites,
	RecentRemember,
	ForeignFavorites,
	MemberTabs,
	FollowKeyboardLayout,

	kCount,
};

[[nodiscard]] QString MarsgramFeatureKey(MarsgramFeature feature);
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

inline constexpr auto kLayoutShortcutCount = 4;
[[nodiscard]] int LayoutShortcut(not_null<Main::Session*> session);
void SetLayoutShortcut(not_null<Main::Session*> session, int index);
[[nodiscard]] int RecentLimit(not_null<Main::Session*> session);
void SetRecentLimit(not_null<Main::Session*> session, int limit);
[[nodiscard]] rpl::producer<int> RecentLimitValue(not_null<Main::Session*> session);
[[nodiscard]] std::vector<PeerId> FavoriteChats(not_null<Main::Session*> session);
void SetFavoriteChats(not_null<Main::Session*> session, std::vector<PeerId> ids);
void ToggleFavoriteChat(not_null<PeerData*> peer);
[[nodiscard]] rpl::producer<> FavoriteChatsChanged(not_null<Main::Session*> session);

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
