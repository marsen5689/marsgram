#include "info/profile/info_profile_member_filters.h"

#include "base/unixtime.h"
#include "boxes/peers/edit_participants_box.h"
#include "data/data_channel.h"
#include "data/data_chat_participant_status.h"
#include "data/data_marsgram.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "data/data_user_names.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/view/history_view_element.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "storage/storage_account.h"
#include "ui/layers/generic_box.h"
#include "ui/ui_utility.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/popup_menu.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"
#include "styles/style_info.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QLocale>
#include <algorithm>
#include <array>
#include <limits>
#include <map>

namespace Info::Profile {
namespace {

// Stored indices are append-only.
enum Filter {
	Admin, Bot, Contact, Online, NonContact, Regular, People, Premium,
	Deleted, Verified, Flagged, Hour, Today, Day, Week, Month, Ago, Hidden,
	Wrote, Silent, Photo, NoPhoto, Username, NoUsername, Collectible,
	Anonymous, Gifts, Rating, Emoji, Phone, Bio, Common, GiftStatus, Channel,
	FilterCount,
};
enum Sort {
	Standard, Ascending, Descending, Seen, Newest, Oldest, Messages, Latest,
	LowId, HighId, Admins, Contacts, PremiumFirst, Stars, GiftCount,
	NamePrice, PhonePrice, SortCount,
};

constexpr auto kPageSize = 40;
constexpr auto kUnknown = std::numeric_limits<qint64>::min();

struct Activity {
	int count = 0;
	TimeId last = 0;
};

struct Member {
	not_null<UserData*> user;
	QString id;
	QString name;
	QString search;
	TimeId joined = 0;
	Activity activity;
	std::array<std::optional<bool>, FilterCount> flags;
	std::array<qint64, SortCount> values = {};
};

struct Options {
	QList<int> quick = { Admin, Bot, Contact, Online };
	std::array<int, FilterCount> modes = {};
	int sort = Standard;
};

struct Browser {
	not_null<Window::SessionController*> controller;
	not_null<PeerData*> peer;
	std::string key;
	std::vector<Member> members;
	std::array<int, FilterCount> counts = {};
	Options options;
	QString query;
	int page = 0;
	Fn<void()> refresh;
};

[[nodiscard]] QStringList Labels() {
	return {
		tr::lng_manage_peer_administrators(tr::now),
		tr::lng_smart_tabs_bots(tr::now),
		tr::lng_menu_contacts(tr::now),
		tr::lng_sr_chat_online(tr::now),
		tr::lng_marsgram_members_noncontact(tr::now),
		tr::lng_marsgram_members_regular(tr::now),
		tr::lng_marsgram_members_people(tr::now),
		u"Premium"_q,
		tr::lng_smart_tabs_deleted(tr::now),
		tr::lng_marsgram_members_verified(tr::now),
		u"SCAM / FAKE"_q,
		tr::lng_marsgram_members_hour(tr::now),
		tr::lng_marsgram_members_today(tr::now),
		tr::lng_marsgram_members_day(tr::now),
		tr::lng_marsgram_members_week(tr::now),
		tr::lng_marsgram_members_month(tr::now),
		tr::lng_marsgram_members_ago(tr::now),
		tr::lng_marsgram_members_hidden(tr::now),
		tr::lng_marsgram_members_wrote(tr::now),
		tr::lng_marsgram_members_silent(tr::now),
		tr::lng_marsgram_members_photo(tr::now),
		tr::lng_marsgram_members_nophoto(tr::now),
		tr::lng_marsgram_members_username(tr::now),
		tr::lng_marsgram_members_nousername(tr::now),
		tr::lng_marsgram_members_collectible(tr::now),
		u"+888"_q,
		tr::lng_marsgram_members_gifts(tr::now),
		tr::lng_marsgram_members_rating(tr::now),
		tr::lng_marsgram_members_emoji(tr::now),
		tr::lng_marsgram_members_phone(tr::now),
		tr::lng_marsgram_members_bio(tr::now),
		tr::lng_marsgram_members_common(tr::now),
		tr::lng_marsgram_members_nft(tr::now),
		tr::lng_marsgram_members_channel(tr::now),
	};
}

[[nodiscard]] QStringList SortLabels() {
	return {
		tr::lng_marsgram_members_standard(tr::now),
		tr::lng_marsgram_members_az(tr::now),
		tr::lng_marsgram_members_za(tr::now),
		tr::lng_marsgram_members_seen(tr::now),
		tr::lng_marsgram_members_new(tr::now),
		tr::lng_marsgram_members_old(tr::now),
		tr::lng_marsgram_members_messages(tr::now),
		tr::lng_marsgram_members_last(tr::now),
		tr::lng_marsgram_members_low(tr::now),
		tr::lng_marsgram_members_high(tr::now),
		tr::lng_marsgram_members_admins(tr::now),
		tr::lng_marsgram_members_contacts(tr::now),
		tr::lng_marsgram_members_premium(tr::now),
		tr::lng_marsgram_members_rating(tr::now),
		tr::lng_marsgram_members_gifts(tr::now),
		tr::lng_marsgram_members_nameprice(tr::now),
		tr::lng_marsgram_members_phoneprice(tr::now),
	};
}

void ReadOptions(Browser &state) {
	const auto data = QJsonDocument::fromJson(
		state.peer->session().local().readPref<QByteArray>(state.key)).object();
	auto &options = state.options;
	const auto sort = data.value(u"sort"_q).toInt();
	if (sort >= 0 && sort < SortCount) {
		options.sort = sort;
	}
	if (data.value(u"quick"_q).isArray()) {
		options.quick.clear();
		for (const auto &entry : data.value(u"quick"_q).toArray()) {
			const auto i = entry.toInt(-1);
			if (i >= 0 && i < FilterCount && !options.quick.contains(i)) {
				options.quick.push_back(i);
			}
		}
	}
	const auto modes = data.value(u"modes"_q).toArray();
	for (auto i = 0; i < FilterCount && i < modes.size(); ++i) {
		options.modes[i] = std::clamp(modes.at(i).toInt(), -1, 1);
	}
}

void SaveOptions(Browser &state) {
	auto quick = QJsonArray();
	auto modes = QJsonArray();
	for (const auto i : state.options.quick) {
		quick.append(i);
	}
	for (const auto mode : state.options.modes) {
		modes.append(mode);
	}
	state.peer->session().local().writePref<QByteArray>(
		state.key,
		QJsonDocument(QJsonObject{
			{ u"quick"_q, quick },
			{ u"modes"_q, modes },
			{ u"sort"_q, state.options.sort },
		}).toJson(QJsonDocument::Compact));
	state.page = 0;
	state.refresh();
}

void Snapshot(
		Browser &state,
		not_null<PeerListContent*> list,
		const ParticipantsAdditionalData &details) {
	const auto peer = state.peer;
	const auto history = peer->owner().historyLoaded(peer->id);
	auto activity = std::map<PeerId, Activity>();
	const auto hasHistory = history && !history->blocks.empty();
	if (hasHistory) {
		for (const auto &block : history->blocks) {
			for (const auto &view : block->messages) {
				const auto item = view->data();
				if (!item->isRegular() || item->isService()) {
					continue;
				}
				auto &stats = activity[item->from()->id];
				++stats.count;
				stats.last = std::max(stats.last, item->date());
			}
		}
	}
	const auto prices = Data::MarsgramFeatureEnabled(
		&peer->session(),
		Data::MarsgramFeature::CollectiblePrices);
	const auto now = base::unixtime::now();
	const auto local = base::unixtime::parse(now);
	const auto today = local.date().startOfDay().toSecsSinceEpoch();
	const auto month = local.addMonths(-1).toSecsSinceEpoch();
	for (auto i = 0; i < list->fullRowsCount(); ++i) {
		const auto row = list->rowAt(i);
		const auto user = row->special() ? nullptr : row->peer()->asUser();
		if (!user) {
			continue;
		}
		const auto id = qint64(peerToUser(user->id).bare);
		auto member = Member{
			.user = user,
			.id = QString::number(id),
			.name = user->name().toCaseFolded(),
			.joined = details.memberSince(user),
			.activity = activity[user->id],
		};
		member.search = member.name + u" @"_q + user->username().toCaseFolded();
		auto &f = member.flags;
		auto &v = member.values;
		v.fill(kUnknown);
		f[Admin] = details.isCreator(user) || details.adminRights(user).has_value();
		f[Bot] = user->isBot();
		f[People] = !user->isBot();
		f[Regular] = !*f[Admin] && !user->isBot();
		if (user->contactStatus() != UserData::ContactStatus::Unknown) {
			f[Contact] = user->isContact();
			f[NonContact] = !user->isContact();
			v[Contacts] = user->isContact();
		}
		f[Premium] = user->isPremium();
		f[Deleted] = user->isInaccessible();
		f[Verified] = user->isVerified();
		f[Flagged] = user->isScam() || user->isFake();
		const auto status = user->lastseen();
		const auto seen = status.onlineTill();
		if (!user->isBot() && !user->isInaccessible()) {
			f[Online] = status.isOnline(now);
			f[Hidden] = status.isHidden();
			if (seen) {
				v[Seen] = std::min(seen, now);
				f[Hour] = seen >= now - 3600;
				f[Today] = seen >= today;
				f[Day] = seen >= now - 86400;
				f[Week] = seen >= now - 7 * 86400;
				f[Month] = seen >= month;
				f[Ago] = seen < month;
			} else {
				f[Ago] = status.isLongAgo();
				if (status.isWithinWeek() || status.isRecently()) {
					f[Week] = true;
					f[Month] = true;
				}
			}
		}
		if (hasHistory) {
			f[Wrote] = member.activity.count > 0;
			f[Silent] = !*f[Wrote];
			v[Messages] = member.activity.count;
			v[Latest] = member.activity.last;
		}
		if (!user->userpicPhotoUnknown()) {
			f[Photo] = user->hasUserpic();
			f[NoPhoto] = !*f[Photo];
		}
		if (user->isLoaded()) {
			f[Username] = !user->username().isEmpty();
			f[NoUsername] = !*f[Username];
			f[Phone] = !user->phone().isEmpty();
			f[Emoji] = bool(user->emojiStatusId());
			f[GiftStatus] = bool(user->emojiStatusId().collectible);
		}
		if (!user->phone().isEmpty()) {
			f[Anonymous] = user->phone().startsWith(u"888"_q);
		}
		if (user->wasFullUpdated()) {
			f[Gifts] = user->peerGiftsCount() > 0;
			f[Rating] = bool(user->starsRating());
			f[Bio] = !user->about().isEmpty();
			f[Common] = user->commonChatsCount() > 0;
			f[Channel] = bool(user->personalChannelId());
			v[GiftCount] = user->peerGiftsCount();
			if (*f[Rating]) {
				v[Stars] = user->starsRating().level;
			}
		}
		const auto price = [&](const QString &key) -> qint64 {
			if (prices) {
				const auto value = Data::GetCollectiblePrices().lookup(key);
				if (value && value->cryptoCurrency == u"TON"_q) {
					return value->cryptoAmount;
				}
			}
			return kUnknown;
		};
		if (user->isLoaded()) {
			f[Collectible] = false;
		}
		for (const auto &name : user->usernames()) {
			member.search += u" @"_q + name.toCaseFolded();
			v[NamePrice] = std::max(v[NamePrice], price(name));
			if (!user->isUsernameEditable(name) || v[NamePrice] != kUnknown) {
				f[Collectible] = true;
			}
		}
		if (f[Anonymous] == true) {
			v[PhonePrice] = price('+' + user->phone());
		}
		if (member.joined > 0) {
			v[Newest] = member.joined;
			v[Oldest] = -qint64(member.joined);
		}
		v[LowId] = -id;
		v[HighId] = id;
		v[Admins] = *f[Admin];
		v[PremiumFirst] = *f[Premium];
		for (auto j = 0; j != FilterCount; ++j) {
			state.counts[j] += (f[j] == true);
		}
		state.members.push_back(std::move(member));
	}
}

void Label(not_null<Ui::VerticalLayout*> parent, const QString &text) {
	parent->add(object_ptr<Ui::FlatLabel>(
		parent, text, st::boxLabel), st::boxRowPadding);
}

void Action(
		not_null<Ui::VerticalLayout*> parent,
		const QString &text,
		Fn<void()> callback) {
	const auto button = parent->add(object_ptr<Ui::SettingsButton>(
		parent, rpl::single(text), st::settingsButtonNoIcon));
	button->setAllowTextLines(2);
	button->setClickedCallback(std::move(callback));
}

[[nodiscard]] QString Mark(int mode) {
	return (mode > 0) ? u"+  "_q : (mode < 0) ? u"-  "_q : QString();
}

enum class Editor { Filters, Quick, Order };

void EditBox(
		not_null<Ui::GenericBox*> box,
		std::shared_ptr<Browser> state,
		Editor editor) {
	const auto quick = editor == Editor::Quick;
	const auto sort = editor == Editor::Order;
	box->setWidth(st::boxWideWidth);
	box->setTitle(quick
		? tr::lng_marsgram_members_quick()
		: sort ? tr::lng_marsgram_members_sort()
		: tr::lng_marsgram_members_edit());
	const auto parent = box->verticalLayout();
	if (!sort) {
		Label(parent, quick
			? tr::lng_marsgram_members_quick_hint(tr::now)
			: tr::lng_marsgram_members_hint(tr::now));
	}
	const auto draft = box->lifetime().make_state<Options>(state->options);
	const auto labels = sort ? SortLabels() : Labels();
	const auto changes = box->lifetime().make_state<rpl::event_stream<>>();
	for (auto i = 0; i < labels.size(); ++i) {
		const auto title = labels.at(i);
		const auto button = parent->add(object_ptr<Ui::SettingsButton>(
			parent,
			changes->events_starting_with({}) | rpl::map([=] {
				if (sort) {
					return Mark(i == draft->sort) + title;
				}
				const auto index = draft->quick.indexOf(i);
				const auto prefix = !quick ? Mark(draft->modes[i])
					: index < 0 ? QString()
					: QString::number(index + 1) + u". "_q;
				return prefix + title + u" ("_q
					+ QString::number(state->counts[i]) + ')';
			}),
			st::settingsButtonNoIcon));
		button->setAllowTextLines(2);
		button->setClickedCallback([=] {
			if (quick) {
				if (!draft->quick.removeOne(i)) {
					draft->quick.push_back(i);
				}
			} else if (sort) {
				draft->sort = i;
			} else {
				auto &mode = draft->modes[i];
				mode = !mode ? 1 : (mode > 0) ? -1 : 0;
			}
			changes->fire({});
		});
	}
	box->addButton(tr::lng_settings_apply(), [=] {
		state->options = *draft;
		SaveOptions(*state);
		box->closeBox();
	});
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	box->addLeftButton(tr::lng_background_reset_default(), [=] {
		if (quick) {
			draft->quick = Options().quick;
		} else if (sort) {
			draft->sort = Standard;
		} else {
			draft->modes.fill(0);
		}
		changes->fire({});
	});
}

[[nodiscard]] std::vector<const Member*> Results(const Browser &state) {
	auto result = std::vector<const Member*>();
	const auto query = state.query.trimmed().toCaseFolded();
	const auto accepts = [&](const Member &member) {
		if (!query.isEmpty() && member.id != query
			&& !member.search.contains(query)) {
			return false;
		}
		for (auto i = 0; i != FilterCount; ++i) {
			const auto mode = state.options.modes[i];
			if (mode && member.flags[i] != (mode > 0)) {
				return false;
			}
		}
		return true;
	};
	for (const auto &member : state.members) {
		if (accepts(member)) {
			result.push_back(&member);
		}
	}
	const auto sort = state.options.sort;
	if (sort != Standard) {
		std::stable_sort(begin(result), end(result), [=](
				const Member *a,
				const Member *b) {
			if (sort == Ascending || sort == Descending) {
				const auto cmp = a->name.localeAwareCompare(b->name);
				return sort == Ascending ? cmp < 0 : cmp > 0;
			}
			return a->values[sort] > b->values[sort];
		});
	}
	return result;
}

void Render(
		not_null<Ui::VerticalLayout*> rows,
		const std::shared_ptr<Browser> &state) {
	rows->clear();
	const auto labels = Labels();
	const auto results = Results(*state);
	const auto controller = state->controller;
	const auto edit = [=](Editor editor) {
		controller->show(Box(EditBox, state, editor));
	};
	auto selected = QStringList();
	for (auto i = 0; i != FilterCount; ++i) {
		if (const auto mode = state->options.modes[i]) {
			selected.push_back(Mark(mode) + labels.at(i));
		}
	}
	Action(rows, tr::lng_marsgram_members_edit(tr::now)
		+ u" ("_q + QString::number(selected.size()) + ')', [=] {
		edit(Editor::Filters);
	});
	if (!selected.empty()) {
		Label(rows, selected.join(u", "_q));
	}
	Action(rows, tr::lng_marsgram_members_sort(tr::now) + u": "_q
		+ SortLabels().at(state->options.sort), [=] {
		edit(Editor::Order);
	});
	Action(rows, tr::lng_marsgram_members_quick(tr::now), [=] {
		edit(Editor::Quick);
	});
	for (const auto i : state->options.quick) {
		Action(rows, Mark(state->options.modes[i]) + labels.at(i)
			+ u" ("_q + QString::number(state->counts[i]) + ')', [=] {
			auto &mode = state->options.modes[i];
			mode = (mode == 1) ? 0 : 1;
			SaveOptions(*state);
		});
	}
	const auto peer = state->peer;
	const auto channel = peer->asChannel();
	if (channel && channel->canViewBanned()) {
		const auto open = [=](ParticipantsRole role) {
			if (channel->canViewBanned()) {
				ParticipantsBoxController::Start(controller, peer, role);
			}
		};
		Action(rows, tr::lng_marsgram_members_restricted(tr::now), [=] {
			open(ParticipantsRole::Restricted);
		});
		Action(rows, tr::lng_removed_list_title(tr::now), [=] {
			open(ParticipantsRole::Kicked);
		});
	}
	const auto size = int(results.size());
	const auto start = state->page * kPageSize;
	const auto finish = std::min(size, start + kPageSize);
	Label(rows, tr::lng_marsgram_members_found(tr::now) + u": "_q
		+ QString::number(size) + u" / "_q + QString::number(state->members.size()));
	if (start > 0) {
		Action(rows, tr::lng_create_group_back(tr::now), [=] {
			--state->page;
			state->refresh();
		});
	}
	for (auto i = start; i < finish; ++i) {
		const auto &member = *results[i];
		const auto user = member.user;
		auto line = u"ID "_q + member.id;
		if (member.joined) {
			line += u" · "_q + tr::lng_marsgram_members_joined(tr::now)
				+ u": "_q + QLocale().toString(
					base::unixtime::parse(member.joined).date(), QLocale::ShortFormat);
		}
		if (member.values[Messages] != kUnknown) {
			line += u" · "_q + tr::lng_marsgram_members_messages(tr::now)
				+ u": "_q + QString::number(member.activity.count);
		}
		Action(rows, user->name() + '\n' + line, [=] {
			controller->showPeerInfo(user);
		});
	}
	if (finish < size) {
		Action(rows, tr::lng_intro_next(tr::now), [=] {
			++state->page;
			state->refresh();
		});
	}
}

void BrowserBox(
		not_null<Ui::GenericBox*> box,
		std::shared_ptr<Browser> state) {
	box->setWidth(st::boxWideWidth);
	box->setTitle(tr::lng_marsgram_members_filters());
	const auto parent = box->verticalLayout();
	const auto field = parent->add(object_ptr<Ui::InputField>(
		parent, st::defaultInputField, tr::lng_marsgram_members_find()),
		st::boxRowPadding);
	Label(parent, tr::lng_marsgram_members_scope(tr::now));
	const auto rows = parent->add(object_ptr<Ui::VerticalLayout>(parent));
	const auto weak = std::weak_ptr<Browser>(state);
	// Rebuild after the button callback returns, not while deleting its sender.
	state->refresh = crl::guard(rows, [=] {
		Ui::PostponeCall(rows, [=] {
			if (const auto strong = weak.lock()) {
				Render(rows, strong);
			}
		});
	});
	field->changes() | rpl::on_next([=] {
		state->query = field->getLastText();
		state->page = 0;
		state->refresh();
	}, field->lifetime());
	box->addLeftButton(tr::lng_background_reset_default(), [=] {
		state->options.modes.fill(0);
		state->options.sort = Standard;
		field->setText(QString());
		SaveOptions(*state);
	});
	box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	Render(rows, state);
}

} // namespace

void ShowMemberFilterMenu(
		not_null<QWidget*> button,
		MemberFilter current,
		Fn<void(MemberFilter)> choose) {
	const auto menu = new Ui::PopupMenu(button, st::popupMenuWithIcons);
	const auto add = [&](MemberFilter value, const QString &text) {
		menu->addAction(text, crl::guard(button, [=] {
			choose(value);
		}), (value == current) ? &st::infoMembersFilterCheck : nullptr);
	};
	add(MemberFilter::All, tr::lng_marsgram_members_all(tr::now));
	add(MemberFilter::Admins, tr::lng_marsgram_members_admins_only(tr::now));
	add(MemberFilter::Bots, tr::lng_marsgram_members_bots(tr::now));
	add(MemberFilter::Contacts, tr::lng_marsgram_members_contacts_only(tr::now));
	menu->popup(button->mapToGlobal(QPoint(0, button->height())));
}

void ApplyMemberFilter(
		not_null<PeerListContent*> list,
		const ParticipantsBoxController &participants,
		MemberFilter filter) {
	const auto &details = participants.participantDetails();
	const auto matches = [&](not_null<UserData*> user) {
		switch (filter) {
		case MemberFilter::All: return true;
		case MemberFilter::Admins:
			return details.isCreator(user) || details.adminRights(user).has_value();
		case MemberFilter::Bots: return user->isBot();
		case MemberFilter::Contacts: return user->isContact();
		}
		Unexpected("Member filter.");
	};
	for (auto i = 0, count = list->fullRowsCount(); i != count; ++i) {
		const auto row = list->rowAt(i);
		const auto user = row->special() ? nullptr : row->peer()->asUser();
		const auto hide = (filter != MemberFilter::All) && (!user || !matches(user));
		if (row->hidden() != hide) {
			list->setRowHidden(row, hide);
		}
	}
}

void ShowMemberFilters(
		not_null<Window::SessionController*> controller,
		not_null<PeerData*> peer,
		not_null<PeerListContent*> list,
		const ParticipantsBoxController &participants) {
	const auto state = std::make_shared<Browser>(Browser{
		.controller = controller,
		.peer = peer,
		.key = "marsgram_members_" + std::to_string(peer->id.value),
	});
	ReadOptions(*state);
	Snapshot(*state, list, participants.participantDetails());
	controller->show(Box(BrowserBox, state));
}

} // namespace Info::Profile
