/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/unique_qptr.h"
#include "ui/rp_widget.h"
#include "ui/userpic_view.h"
#include "ui/widgets/tooltip.h"

class PeerData;

namespace Main {
class Session;
} // namespace Main

namespace Window {
class SessionController;
} // namespace Window

namespace Ui {
class PopupMenu;
} // namespace Ui

namespace Dialogs {

Ui::RpWidget *CreateFavoritesDock(
	not_null<Ui::RpWidget*> parent,
	not_null<Window::SessionController*> controller);

class RecentChatsBar final : public Ui::RpWidget, public Ui::AbstractTooltipShower {
public:
	RecentChatsBar(
		QWidget *parent,
		not_null<Window::SessionController*> controller,
		bool favorites = false);
	~RecentChatsBar() override;

	struct Metrics {
		int height = 0;
		int photo = 0;
		int skip = 0;
		int padding = 0;
		int badge = 0;
		int badgePadding = 0;
		int badgeShift = 0;
		int badgeIcon = 0;
		int mark = 0;
		int pin = 0;
		int pinIcon = 0;
		style::font font;
	};

	void pushPeer(not_null<PeerData*> peer);
	[[nodiscard]] int preferredWidth() const { return contentWidth(); }
	[[nodiscard]] auto itemsUpdates() const { return _itemsUpdates.events(); }

	[[nodiscard]] bool empty() const {
		return _empty.current();
	}
	[[nodiscard]] rpl::producer<bool> emptyValue() const {
		return _empty.value();
	}
	[[nodiscard]] rpl::producer<not_null<PeerData*>> peerClicked() const {
		return _peerClicked.events();
	}

	// Ui::AbstractTooltipShower interface.
	QString tooltipText() const override;
	QPoint tooltipPos() const override;
	bool tooltipWindowActive() const override;

protected:
	bool eventHook(QEvent *e) override;
	void paintEvent(QPaintEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void leaveEventHook(QEvent *e) override;
	void wheelEvent(QWheelEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;
	void contextMenuEvent(QContextMenuEvent *e) override;

private:
	struct Item {
		not_null<PeerData*> peer;
		Ui::PeerUserpicView userpicView;
		Ui::PeerUserpicView accountView;
	};

	[[nodiscard]] bool hasPeer(not_null<PeerData*> peer) const;
	[[nodiscard]] bool isPinned(not_null<PeerData*> peer) const;
	void addPeer(not_null<PeerData*> peer);
	void togglePinned(not_null<PeerData*> peer);
	void removePeer(not_null<PeerData*> peer);
	void clearUnpinned();
	void hidePeer(PeerId peerId);
	void saveHistory() const;
	void itemsChanged();
	void rebuildVisible();
	void watchFavorites();
	void refreshEmpty();
	void applyPhotoSize(int size);
	[[nodiscard]] int photoTop() const;
	[[nodiscard]] int itemLeft(int index) const;
	[[nodiscard]] int itemAt(QPoint pos) const;
	[[nodiscard]] int maxScrollX() const;
	[[nodiscard]] int contentWidth() const;
	void scrollToStart();

	const not_null<Window::SessionController*> _controller;
	const not_null<Main::Session*> _session;

	Metrics _metrics;
	const bool _favorites = false;
	bool _names = false;
	rpl::lifetime _accountsLifetime;
	rpl::lifetime _sourcesLifetime;
	rpl::event_stream<> _itemsUpdates;
	std::vector<int> _visible;
	std::vector<Item> _items;
	std::vector<PeerId> _pinned;
	std::vector<PeerId> _hidden;
	base::unique_qptr<Ui::PopupMenu> _menu;
	rpl::variable<bool> _empty = true;
	rpl::event_stream<not_null<PeerData*>> _peerClicked;

	int _scrollX = 0;
	int _hoveredIndex = -1;
	int _pressedIndex = -1;
	QPoint _pressPos;
	int _scrollStart = 0;
	bool _dragging = false;
	bool _enabled = true;
	bool _badges = true;

};

} // namespace Dialogs
