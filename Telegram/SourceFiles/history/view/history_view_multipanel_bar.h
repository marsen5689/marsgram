/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/weak_ptr.h"
#include "ui/wrap/slide_wrap.h"

#include <array>

class History;
class PeerData;
class QJsonObject;

namespace Main {
class Session;
} // namespace Main

namespace Data {
class ForumTopic;
class SavedSublist;
} // namespace Data

namespace Ui {
class GenericBox;
class IconButton;
class PlainShadow;
class PopupMenu;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace HistoryView {

[[nodiscard]] QJsonObject MultipanelSettings(not_null<Main::Session*> session);
[[nodiscard]] bool ValidMultipanelSettings(const QJsonObject &settings);
void ApplyMultipanelSettings(
	not_null<Main::Session*> session,
	const QJsonObject &settings);

void MultipanelSettingsBox(
	not_null<Ui::GenericBox*> box,
	not_null<Window::SessionController*> controller);

class MultipanelBar final {
public:
	MultipanelBar(
		not_null<QWidget*> parent,
		not_null<Window::SessionController*> controller,
		not_null<History*> history,
		Data::ForumTopic *topic = nullptr,
		Data::SavedSublist *sublist = nullptr);
	~MultipanelBar();

	void raise();
	void finishAnimating();

	void setShadowGeometryPostprocess(Fn<QRect(QRect)> postprocess);

	void move(int x, int y);
	void resizeToWidth(int width);
	[[nodiscard]] int height() const;
	[[nodiscard]] rpl::producer<int> heightValue() const;

	[[nodiscard]] rpl::lifetime &lifetime() {
		return _wrap.lifetime();
	}

private:
	static constexpr auto kButtonsCount = 12;
	static constexpr auto kMediaButtonsCount = 7;

	void setup();
	void updateShadowGeometry(QRect wrapGeometry);
	void refreshSubscriptions();
	void refreshButtons(anim::type animated);
	void openButton(int index);
	void layoutButtons(int width);
	void showContextMenu(QPoint globalPos);
	[[nodiscard]] PeerData *resolveMigrated() const;

	const not_null<Window::SessionController*> _controller;
	const not_null<History*> _history;
	const not_null<PeerData*> _peer;
	const MsgId _topicRootId = 0;
	const base::weak_ptr<Data::SavedSublist> _sublist;
	const PeerId _monoforumPeerId = 0;
	PeerData *_migrated = nullptr;

	Ui::SlideWrap<> _wrap;
	std::unique_ptr<Ui::PlainShadow> _shadow;
	Fn<QRect(QRect)> _shadowGeometryPostprocess;
	std::array<Ui::IconButton*, kButtonsCount> _buttons = {};
	std::array<int, kMediaButtonsCount> _mediaCounts = {};
	std::array<bool, kMediaButtonsCount> _mediaSubscribed = {};
	uchar _chatType = 0;
	bool _inited = false;
	bool _refreshingSubscriptions = false;
	bool _shouldBeShown = false;

	base::unique_qptr<Ui::PopupMenu> _menu;
	std::array<rpl::lifetime, kMediaButtonsCount> _mediaLifetimes;

};

} // namespace HistoryView
