/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "info/profile/info_profile_members.h"

#include <rpl/combine.h>
#include "boxes/peers/add_participants_box.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_marsgram.h"
#include "data/data_user.h"
#include "info/members/info_members_widget.h"
#include "info/profile/info_profile_icon.h"
#include "info/profile/info_profile_member_filters.h"
#include "info/profile/info_profile_members_controllers.h"
#include "info/profile/info_profile_values.h"
#include "info/profile/info_profile_values.h"
#include "info/profile/info_profile_widget.h"
#include "info/info_content_widget.h"
#include "info/info_controller.h"
#include "info/info_memento.h"
#include "lang/lang_keys.h"
#include "ui/boxes/confirm_box.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/discrete_sliders.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/scroll_area.h"
#include "ui/wrap/padding_wrap.h"
#include "ui/search_field_controller.h"
#include "window/window_session_controller.h"

#include "styles/style_boxes.h"
#include "styles/style_info.h"

namespace Info {
namespace Profile {
namespace {

constexpr auto kEnableSearchMembersAfterCount = 20;

} // namespace

Members::Members(
	QWidget *parent,
	not_null<Controller*> controller,
	bool skipHeader)
: RpWidget(parent)
, _show(controller->uiShow())
, _controller(controller)
, _skipHeader(skipHeader)
, _peer(_controller->key().peer())
, _listController(CreateMembersController(controller, _peer)) {
	_listController->setStoriesShown(true);
	setupHeader();
	setupList();
	setContent(_list.data());
	_listController->setDelegate(static_cast<PeerListDelegate*>(this));

	_controller->searchFieldController()->queryValue(
	) | rpl::on_next([this](QString &&query) {
		applySearchQuery(query);
	}, lifetime());
	MembersCountValue(
		_peer
	) | rpl::on_next([this](int count) {
		const auto enabled = (count >= kEnableSearchMembersAfterCount);
		_controller->setSearchEnabledByContent(enabled);
	}, lifetime());
}

int Members::desiredHeight() const {
	if (_filter != MemberFilter::All) {
		return height();
	}
	auto desired = _list->y();
	desired += _list->fullRowsCount() * st::infoMembersList.item.height;
	return std::max(height(), desired);
}

rpl::producer<int> Members::onlineCountValue() const {
	return _listController->onlineCountValue();
}

rpl::producer<int> Members::fullCountValue() const {
	return _listController->fullCountValue();
}

rpl::producer<Ui::ScrollToRequest> Members::scrollToRequests() const {
	return _scrollToRequests.events();
}

void Members::applySearchQuery(const QString &query) {
	peerListScrollToTop();
	const auto wasSearching = _searching;
	_searching = !query.isEmpty();
	if (!wasSearching && _searching && _filter != MemberFilter::All) {
		ApplyMemberFilter(_list.data(), *_listController, MemberFilter::All);
	}
	content()->searchQueryChanged(query);
	if (wasSearching && !_searching && _filter != MemberFilter::All) {
		peerListRefreshRows();
	}
}

void Members::setGroupByRole(bool grouped) {
	_listController->setGroupByRole(grouped);
}

rpl::producer<bool> Members::groupByRoleValue() const {
	return _listController->groupByRoleValue();
}

rpl::producer<bool> Members::groupByRoleAvailableValue() const {
	return _listController->groupByRoleAvailableValue();
}

rpl::producer<bool> Members::rowsVisibleValue() const {
	return _rowsVisible.value();
}

std::unique_ptr<MembersState> Members::saveState() {
	auto result = std::make_unique<MembersState>();
	result->filter = _filter;
	// PeerListContent saves search results, not temporary row visibility.
	const auto filtered = !_searching && _filter != MemberFilter::All;
	if (filtered) {
		ApplyMemberFilter(_list.data(), *_listController, MemberFilter::All);
	}
	result->list = _listController->saveState();
	if (filtered) {
		ApplyMemberFilter(_list.data(), *_listController, _filter);
	}
	if (result->list->searchQuery.isEmpty()) {
		result->list->filterResults.clear();
	}
	//if (_searchShown) {
	//	result->search = _searchField->getLastText();
	//}
	return result;
}

void Members::restoreState(std::unique_ptr<MembersState> state) {
	if (!state) {
		return;
	}
	if (_filter != MemberFilter::All) {
		ApplyMemberFilter(_list.data(), *_listController, MemberFilter::All);
		_filter = MemberFilter::All;
	}
	_searching = state->list && !state->list->searchQuery.isEmpty();
	_listController->restoreState(std::move(state->list));
	if (_filterButton) {
		setMemberFilter(state->filter);
	}
	//updateSearchEnabledByContent();
	//if (!_controller->searchFieldController()->query().isEmpty()) {
	//	if (!_searchShown) {
	//		toggleSearch(anim::type::instant);
	//	}
	//} else if (_searchShown) {
	//	toggleSearch(anim::type::instant);
	//}
}

void Members::setupHeader() {
	if (_skipHeader
		|| (_controller->section().type() == Section::Type::Members)) {
		return;
	}
	_header = object_ptr<Ui::FixedHeightWidget>(
		this,
		st::infoMembersHeader);
	auto parent = _header.data();

	_openMembers = Ui::CreateChild<Ui::SettingsButton>(
		parent,
		rpl::single(QString()));
	// _openMembers->setAccessibleName(tr::lng_manage_peer_members(tr::now));

	object_ptr<FloatingIcon>(
		parent,
		st::infoIconMembers,
		st::infoGroupMembersIconPosition);

	_titleWrap = Ui::CreateChild<Ui::RpWidget>(parent);
	_title = setupTitle();
	_addMember = Ui::CreateChild<Ui::IconButton>(
		_openMembers,
		st::infoMembersAddMember);
	_addMember->setAccessibleName(tr::lng_channel_add_members(tr::now));
	//_searchField = _controller->searchFieldController()->createField(
	//	parent,
	//	st::infoMembersSearchField);
	_search = Ui::CreateChild<Ui::IconButton>(
		_openMembers,
		st::infoMembersSearch);
	_search->setAccessibleName(tr::lng_participant_filter(tr::now));
	_filterButton = Ui::CreateChild<Ui::IconButton>(
		_openMembers,
		st::infoMembersFilter);
	_filterButton->setAccessibleName(tr::lng_marsgram_members_filter(tr::now));
	_filterButton->setClickedCallback([this] {
		ShowMemberFilterMenu(_filterButton, _filter, [this](MemberFilter filter) {
			setMemberFilter(filter);
		});
	});
	//_cancelSearch = Ui::CreateChild<Ui::CrossButton>(
	//	parent,
	//	st::infoMembersCancelSearch);

	setupButtons();

	//_controller->wrapValue(
	//) | rpl::on_next([this](Wrap wrap) {
	//	_wrap = wrap;
	//	updateSearchOverrides();
	//}, lifetime());
	widthValue(
	) | rpl::on_next([this](int width) {
		_header->resizeToWidth(width);
	}, _header->lifetime());
}

object_ptr<Ui::FlatLabel> Members::setupTitle() {
	auto visible = _peer->isMegagroup()
		? CanViewParticipantsValue(_peer->asMegagroup())
		: rpl::single(true);
	auto text = rpl::conditional(
		std::move(visible),
		tr::lng_chat_status_members(
			lt_count_decimal,
			MembersCountValue(_peer) | tr::to_count(),
			tr::upper),
		tr::lng_channel_admins(tr::upper));
	rpl::duplicate(text) | rpl::on_next([=](const QString &v) {
		_openMembers->setAccessibleName(v);
	}, _openMembers->lifetime());
	auto result = object_ptr<Ui::FlatLabel>(
		_titleWrap,
		std::move(text),
		st::infoBlockHeaderLabel);
	result->setAttribute(Qt::WA_TransparentForMouseEvents);
	return result;
}

void Members::setupButtons() {
	using namespace rpl::mappers;

	_openMembers->addClickHandler([this] {
		showMembersWithSearch(false);
	});

	//_searchField->hide();
	//_cancelSearch->setVisible(false);

	auto visible = _peer->isMegagroup()
		? CanViewParticipantsValue(_peer->asMegagroup())
		: rpl::single(true);
	rpl::duplicate(visible) | rpl::on_next([=](bool visible) {
		_openMembers->setVisible(visible);
	}, lifetime());

	auto addMemberShown = CanAddMemberValue(
		_peer
	) | rpl::start_spawning(lifetime());
	_addMember->showOn(rpl::duplicate(addMemberShown));
	_addMember->addClickHandler([this] { // TODO throttle(ripple duration)
		this->addMember();
	});

	auto searchShown = MembersCountValue(_peer)
		| rpl::map(_1 >= kEnableSearchMembersAfterCount)
		| rpl::distinct_until_changed()
		| rpl::start_spawning(lifetime());
	_search->showOn(rpl::duplicate(searchShown));
	_search->addClickHandler([this] { // TODO throttle(ripple duration)
		this->showMembersWithSearch(true);
	});
	//_cancelSearch->addClickHandler([this] {
	//	this->cancelSearch();
	//});

	rpl::combine(
		std::move(addMemberShown),
		std::move(searchShown),
		std::move(visible)
	) | rpl::on_next([this] {
		updateHeaderControlsGeometry(width());
	}, lifetime());
}

void Members::setupList() {
	const auto header = _header ? _header->height() : 0;
	if (_peer->isChat() || !_peer->asChannel() || _peer->asChannel()->canViewMembers()) {
		_filterTabs = Ui::CreateChild<Ui::SettingsSlider>(this);
		_filterTabs->setSections(std::vector<QString>{
			tr::lng_marsgram_members_all(tr::now),
			tr::lng_marsgram_admins_short(tr::now),
			tr::lng_marsgram_members_bots(tr::now),
			tr::lng_marsgram_members_contacts_only(tr::now),
		});
		_filterTabs->sectionActivated() | rpl::on_next([=](int index) {
			if (index >= 0 && index < 4) {
				setMemberFilter(MemberFilter(index));
			}
		}, _filterTabs->lifetime());
	}
	_listController->setStyleOverrides(&st::infoMembersList);
	_listController->setStoriesShown(true);
	_list = object_ptr<ListWidget>(
		this,
		_listController.get());
	_list->scrollToRequests(
	) | rpl::on_next([this](Ui::ScrollToRequest request) {
		auto addmin = (request.ymin < 0) ? 0 : _list->y();
		auto addmax = (request.ymax < 0) ? 0 : _list->y();
		_scrollToRequests.fire({
			request.ymin + addmin,
			request.ymax + addmax });
	}, _list->lifetime());
	widthValue(
	) | rpl::on_next([this](int newWidth) {
		if (_filterTabs) {
			_filterTabs->resizeToWidth(newWidth);
		}
		_list->resizeToWidth(newWidth);
	}, _list->lifetime());
	rpl::combine(
		_list->heightValue(),
		Data::MarsgramFeatureValue(&_peer->session(), Data::MarsgramFeature::MemberTabs)
	) | rpl::on_next([=](int listHeight, bool enabled) {
		if (_filterTabs) {
			_filterTabs->moveToLeft(0, header);
			_filterTabs->setVisible(enabled);
			if (!enabled && !_filterButton && _filter != MemberFilter::All) {
				setMemberFilter(MemberFilter::All);
				listHeight = _list->height();
			}
		}
		const auto topSkip = header + ((_filterTabs && enabled) ? _filterTabs->height() : 0);
		_list->moveToLeft(0, topSkip);
		auto newHeight = (listHeight > st::membersMarginBottom)
			? (topSkip
				+ listHeight
				+ st::membersMarginBottom)
			: topSkip;
		resize(width(), newHeight);
	}, _list->lifetime());
}

int Members::resizeGetHeight(int newWidth) {
	if (_header) {
		updateHeaderControlsGeometry(newWidth);
	}
	return heightNoMargins();
}

//void Members::updateSearchEnabledByContent() {
//	_controller->setSearchEnabledByContent(
//		peerListFullRowsCount() >= kEnableSearchMembersAfterCount);
//}

void Members::updateHeaderControlsGeometry(int newWidth) {
	_openMembers->setGeometry(0, st::infoProfileSkip, newWidth, st::infoMembersButton.height);

	auto availableWidth = newWidth
		- st::infoMembersButtonPosition.x();

	//auto cancelLeft = availableWidth - _cancelSearch->width();
	//_cancelSearch->moveToLeft(
	//	cancelLeft,
	//	st::infoMembersButtonPosition.y());

	//auto searchShownLeft = st::infoIconPosition.x()
	//	- st::infoMembersSearch.iconPosition.x();
	//auto searchHiddenLeft = availableWidth - _search->width();
	//auto searchShown = _searchShownAnimation.value(_searchShown ? 1. : 0.);
	//auto searchCurrentLeft = anim::interpolate(
	//	searchHiddenLeft,
	//	searchShownLeft,
	//	searchShown);
	//_search->moveToLeft(
	//	searchCurrentLeft,
	//	st::infoMembersButtonPosition.y());

	//if (!_search->isHidden()) {
	//	availableWidth -= st::infoMembersSearch.width;
	//}
	_addMember->moveToLeft(
		availableWidth - _addMember->width(),
		st::infoMembersButtonPosition.y(),
		newWidth);
	if (!_addMember->isHidden()) {
		availableWidth -= _addMember->width();
	}
	_search->moveToLeft(
		availableWidth - _search->width(),
		st::infoMembersButtonPosition.y(),
		newWidth);
	if (!_search->isHidden()) {
		availableWidth -= _search->width();
	}
	availableWidth -= _filterButton->width();
	_filterButton->moveToLeft(
		availableWidth,
		st::infoMembersButtonPosition.y(),
		newWidth);

	//auto fieldLeft = anim::interpolate(
	//	cancelLeft,
	//	st::infoBlockHeaderPosition.x(),
	//	searchShown);
	//_searchField->setGeometryToLeft(
	//	fieldLeft,
	//	st::infoMembersSearchTop,
	//	cancelLeft - fieldLeft,
	//	_searchField->height());

	//_titleWrap->resize(
	//	searchCurrentLeft - st::infoBlockHeaderPosition.x(),
	//	_title->height());
	_titleWrap->resize(
		std::max(0, availableWidth - st::infoBlockHeaderPosition.x()),
		_title->height());
	_titleWrap->moveToLeft(
		st::infoBlockHeaderPosition.x(),
		st::infoBlockHeaderPosition.y(),
		newWidth);
	_titleWrap->setAttribute(Qt::WA_TransparentForMouseEvents);

	//_title->resizeToWidth(searchHiddenLeft);
	_title->resizeToWidth(_titleWrap->width());
	_title->moveToLeft(0, 0);
}

void Members::addMember() {
	if (const auto chat = _peer->asChat()) {
		AddParticipantsBoxController::Start(_controller, chat);
	} else if (const auto channel = _peer->asChannel()) {
		const auto state = _listController->saveState();
		const auto users = ranges::views::all(
			state->list
		) | ranges::views::transform([](not_null<PeerData*> peer) {
			return peer->asUser();
		}) | ranges::to_vector;
		AddParticipantsBoxController::Start(
			_controller,
			channel,
			{ users.begin(), users.end() });
	}
}

void Members::showMembersWithSearch(bool withSearch) {
	//if (!_searchShown) {
	//	toggleSearch();
	//}
	auto contentMemento = std::make_shared<Info::Members::Memento>(
		_controller);
	contentMemento->setState(saveState());
	contentMemento->setSearchStartsFocused(withSearch);
	auto mementoStack = std::vector<std::shared_ptr<ContentMemento>>();
	mementoStack.push_back(std::move(contentMemento));
	_controller->showSection(
		std::make_shared<Info::Memento>(std::move(mementoStack)));
}

//void Members::toggleSearch(anim::type animated) {
//	_searchShown = !_searchShown;
//	_cancelSearch->toggle(_searchShown, animated);
//	if (animated == anim::type::normal) {
//		_searchShownAnimation.start(
//			[this] { searchAnimationCallback(); },
//			_searchShown ? 0. : 1.,
//			_searchShown ? 1. : 0.,
//			st::slideWrapDuration);
//	} else {
//		_searchShownAnimation.finish();
//		searchAnimationCallback();
//	}
//	_search->setDisabled(_searchShown);
//	if (_searchShown) {
//		_searchField->show();
//		_searchField->setFocus();
//	} else {
//		setFocus();
//	}
//}
//
//void Members::searchAnimationCallback() {
//	if (!_searchShownAnimation.animating()) {
//		_searchField->setVisible(_searchShown);
//		updateSearchOverrides();
//		_search->setPointerCursor(!_searchShown);
//	}
//	updateHeaderControlsGeometry(width());
//}
//
//void Members::updateSearchOverrides() {
//	auto iconOverride = !_searchShown
//		? nullptr
//		: (_wrap == Wrap::Layer)
//		? &st::infoMembersSearchActiveLayer
//		: &st::infoMembersSearchActive;
//	_search->setIconOverride(iconOverride, iconOverride);
//}
//
//void Members::cancelSearch() {
//	if (_searchShown) {
//		if (!_searchField->getLastText().isEmpty()) {
//			_searchField->setText(QString());
//			_searchField->setFocus();
//		} else {
//			toggleSearch();
//		}
//	}
//}

void Members::visibleTopBottomUpdated(
		int visibleTop,
		int visibleBottom) {
	setChildVisibleTopBottom(_list, visibleTop, visibleBottom);
	const auto top = _list->y();
	_rowsVisible = (visibleBottom > top)
		&& (visibleTop < top + _list->height());
}

void Members::peerListSetTitle(rpl::producer<QString> title) {
}

void Members::peerListSetAdditionalTitle(rpl::producer<QString> title) {
}

bool Members::peerListIsRowChecked(not_null<PeerListRow*> row) {
	return false;
}

int Members::peerListSelectedRowsCount() {
	return 0;
}

void Members::peerListScrollToTop() {
	_scrollToRequests.fire({ -1, -1 });
}

void Members::setMemberFilter(MemberFilter filter) {
	if (_filter == filter) {
		return;
	}
	_filter = filter;
	if (_filterTabs && _filterTabs->activeSection() != int(filter)) {
		_filterTabs->setActiveSectionFast(int(filter));
	}
	if (filter == MemberFilter::Admins) {
		_listController->loadMemberAdmins();
	}
	if (!_searching) {
		ApplyMemberFilter(_list.data(), *_listController, _filter);
		_list->refreshRows();
	}
}

void Members::peerListRefreshRows() {
	if (!_searching && _filter != MemberFilter::All) {
		ApplyMemberFilter(_list.data(), *_listController, _filter);
	}
	_list->refreshRows();
}

void Members::peerListAddSelectedPeerInBunch(not_null<PeerData*> peer) {
	Unexpected("Item selection in Info::Profile::Members.");
}

void Members::peerListAddSelectedRowInBunch(not_null<PeerListRow*> row) {
	Unexpected("Item selection in Info::Profile::Members.");
}

void Members::peerListFinishSelectedRowsBunch() {
}

std::shared_ptr<Main::SessionShow> Members::peerListUiShow() {
	return _show;
}

void Members::peerListSetDescription(
		object_ptr<Ui::FlatLabel> description) {
	description.destroy();
}

} // namespace Profile
} // namespace Info
