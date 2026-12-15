#include "core/marsgram_settings.h"

#include "api/api_marsgram_backup.h"
#include "base/timer.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "data/data_ghost_read.h"
#include "data/data_marsgram.h"
#include "data/data_marsgram_layout.h"
#include "data/data_smart_tabs.h"
#include "history/view/history_view_multipanel_bar.h"
#include "main/main_session.h"
#include "storage/storage_account.h"
#include "ui/filter_icons.h"

#include <QtCore/QDateTime>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>

namespace Core {
namespace {

using Feature = Data::MarsgramFeature;
using Session = not_null<Main::Session*>;

constexpr auto kShared = "marsgram_shared_settings"_cs;
constexpr auto kWeekly = "marsgram_weekly_account"_cs;
constexpr auto kLast = "marsgram_last_backup"_cs;
constexpr auto kWeek = 7 * 24 * 60 * 60;
constexpr auto kCheckInterval = crl::time(15 * 60 * 1000);
constexpr auto kVersion = 1;

struct SettingsState {
	bool applying = false;
	rpl::event_stream<> changed;
	rpl::event_stream<QJsonObject> shared;
	base::flat_set<Main::Session*> sending;
};

[[nodiscard]] SettingsState &State() {
	static auto state = SettingsState();
	return state;
}

[[nodiscard]] QJsonArray Tabs(Session session) {
	auto tabs = QJsonArray();
	for (const auto &entry : Data::SmartTabsList(session)) {
		tabs.append(QJsonObject{
			{ u"icon"_q, int(entry.icon) },
			{ u"enabled"_q, entry.enabled },
			{ u"sort"_q, int(entry.sort) },
			{ u"ignore_muted"_q, entry.ignoreMuted },
		});
	}
	return tabs;
}

[[nodiscard]] QJsonObject Snapshot(Session session) {
	auto result = QJsonObject{
		{ u"format"_q, u"marsgram"_q },
		{ u"version"_q, kVersion },
		{ u"photo_size"_q, Data::RecentChatsPhotoSize(session) },
		{ u"recent_limit"_q, Data::RecentLimit(session) },
		{ u"layout_shortcut"_q, Data::LayoutShortcut(session) },
		{ u"ghost_read"_q, Data::GhostReadEnabled(session) },
		{ u"ghost_action"_q, Data::GhostReadOnAction(session) },
		{ u"smart_tabs"_q, Data::SmartTabsEnabled(session) },
		{ u"archive"_q, Data::SmartTabsIncludeArchive(session) },
		{ u"tabs"_q, Tabs(session) },
		{ u"panel"_q, HistoryView::MultipanelSettings(session) },
		{ u"layouts"_q, Data::MarsgramLayouts(session) },
	};
	for (auto i = 0; i != int(Feature::kCount); ++i) {
		result.insert(
			Data::MarsgramFeatureKey(Feature(i)),
			Data::MarsgramFeatureEnabled(session, Feature(i)));
	}
	return result;
}

[[nodiscard]] QJsonObject Parse(const QByteArray &bytes) {
	if (bytes.isEmpty() || bytes.size() > kMarsgramBackupLimit) {
		return {};
	}
	const auto data = QJsonDocument::fromJson(bytes).object();
	const auto size = data.value(u"photo_size"_q).toInt();
	const auto tabs = data.value(u"tabs"_q).toArray();
	const auto layouts = data.value(u"layouts"_q);
	if (!layouts.isUndefined()
		&& (!layouts.isObject() || !Data::ValidMarsgramLayouts(layouts.toObject()))) {
		return {};
	}
	if (data.value(u"format"_q).toString() != u"marsgram"_q
		|| data.value(u"version"_q).toInt() != kVersion
		|| size < Data::kRecentChatsPhotoSizeMin
		|| size > Data::kRecentChatsPhotoSizeMax
		|| !data.value(u"ghost_read"_q).isBool()
		|| !data.value(u"ghost_action"_q).isBool()
		|| !data.value(u"smart_tabs"_q).isBool()
		|| !data.value(u"archive"_q).isBool()
		|| tabs.size() != int(Data::SmartTab::kCount)
		|| !HistoryView::ValidMultipanelSettings(
			data.value(u"panel"_q).toObject())) {
		return {};
	}
	const auto limit = data.value(u"recent_limit"_q);
	const auto shortcut = data.value(u"layout_shortcut"_q);
	if (!shortcut.isUndefined() && (shortcut.toInt(-1) < 0
		|| shortcut.toInt(-1) >= Data::kLayoutShortcutCount)) {
		return {};
	}
	if (!limit.isUndefined() && (limit.toInt() < 1 || limit.toInt() > 100)) {
		return {};
	}
	for (auto i = 0; i != int(Feature::kCount); ++i) {
		const auto value = data.value(Data::MarsgramFeatureKey(Feature(i)));
		if (!value.isBool() && !(i >= int(Feature::FavoritesBar) && value.isUndefined())) {
			return {};
		}
	}
	for (const auto &entry : tabs) {
		const auto tab = entry.toObject();
		const auto icon = tab.value(u"icon"_q).toInt(-1);
		const auto sort = tab.value(u"sort"_q);
		const auto muted = tab.value(u"ignore_muted"_q);
		if (!tab.value(u"enabled"_q).isBool()
			|| (!sort.isUndefined() && (sort.toInt(-1) < 0
				|| sort.toInt() >= int(Data::SmartSort::Count)))
			|| (!muted.isUndefined() && !muted.isBool())
			|| icon < 0
			|| icon >= int(Ui::FilterIcon::Edit)) {
			return {};
		}
	}
	return data;
}

void Apply(Session session, const QJsonObject &data) {
	if (data.isEmpty()) {
		return;
	}
	const auto guard = gsl::finally([] { State().applying = false; });
	State().applying = true;
	for (auto i = 0; i != int(Feature::kCount); ++i) {
		const auto key = Data::MarsgramFeatureKey(Feature(i));
		if (!data.contains(key)) {
			continue;
		}
		Data::SetMarsgramFeatureEnabled(
			session,
			Feature(i),
			data.value(key).toBool());
	}
	Data::SetRecentChatsPhotoSize(session, data.value(u"photo_size"_q).toInt());
	if (data.contains(u"layout_shortcut"_q)) {
		Data::SetLayoutShortcut(session, data.value(u"layout_shortcut"_q).toInt());
	}
	if (data.contains(u"recent_limit"_q)) {
		Data::SetRecentLimit(session, data.value(u"recent_limit"_q).toInt());
	}
	Data::SetGhostReadEnabled(session, data.value(u"ghost_read"_q).toBool());
	Data::SetGhostReadOnAction(session, data.value(u"ghost_action"_q).toBool());
	Data::SetSmartTabsEnabled(session, data.value(u"smart_tabs"_q).toBool());
	Data::SetSmartTabsIncludeArchive(session, data.value(u"archive"_q).toBool());
	const auto tabs = data.value(u"tabs"_q).toArray();
	if (tabs != Tabs(session)) {
		auto list = Data::SmartTabsList(session);
		for (auto &entry : list) {
			const auto tab = tabs.at(int(entry.tab)).toObject();
			entry.icon = Ui::FilterIcon(tab.value(u"icon"_q).toInt());
			entry.enabled = tab.value(u"enabled"_q).toBool();
			entry.sort = Data::SmartSort(tab.value(u"sort"_q).toInt(int(entry.sort)));
			entry.ignoreMuted = tab.value(u"ignore_muted"_q).toBool(entry.ignoreMuted);
		}
		Data::SetSmartTabsList(session, std::move(list));
	}
	HistoryView::ApplyMultipanelSettings(
		session,
		data.value(u"panel"_q).toObject());
	if (data.contains(u"layouts"_q)) {
		Data::ApplyMarsgramLayouts(session, data.value(u"layouts"_q).toObject());
	}
}

void Publish(Session session) {
	const auto snapshot = Snapshot(session);
	App().settings().writePref<QByteArray>(
		kShared,
		QJsonDocument(snapshot).toJson(QJsonDocument::Compact));
	State().shared.fire_copy(snapshot);
}

void Send(Session session, bool automatic, Fn<void(bool)> done) {
	if (!State().sending.emplace(session.get()).second) {
		if (done) {
			done(false);
		}
		return;
	}
	Api::SendMarsgramBackup(
		session,
		MarsgramBackupName(),
		ExportMarsgramSettings(session),
		automatic,
		[=](bool success) {
			State().sending.remove(session.get());
			if (success) {
				session->local().writePref<QByteArray>(
					kLast,
					QByteArray::number(QDateTime::currentSecsSinceEpoch()));
				State().changed.fire({});
			}
			if (done) {
				done(success);
			}
		});
}

void CheckBackup(Session session) {
	if (!MarsgramWeeklyBackup(session)) {
		return;
	}
	const auto last = MarsgramLastBackup(session);
	const auto now = QDateTime::currentDateTime();
	if (!last.isValid() || last > now || last.secsTo(now) >= kWeek) {
		Send(session, true, nullptr);
	}
}

} // namespace

void StartMarsgramSettings(Session session) {
	Apply(session, Parse(App().settings().readPref<QByteArray>(kShared)));
	State().shared.events() | rpl::on_next([=](const QJsonObject &data) {
		Apply(session, data);
	}, session->lifetime());
	session->lifetime().add([=] {
		State().sending.remove(session.get());
	});
	session->lifetime().make_state<base::Timer>([=] {
		CheckBackup(session);
	})->callEach(kCheckInterval);
	CheckBackup(session);
}

void MarsgramSettingsChanged(Session session) {
	if (State().applying) {
		return;
	}
	if (MarsgramSettingsShared()) {
		Publish(session);
	}
	State().changed.fire({});
}

rpl::producer<> MarsgramSettingsChanges() {
	return State().changed.events();
}

bool MarsgramSettingsShared() {
	return !App().settings().readPref<QByteArray>(kShared).isEmpty();
}

void SetMarsgramSettingsShared(Session session, bool shared) {
	if (shared) {
		Publish(session);
	} else {
		App().settings().clearPref(kShared);
	}
	State().changed.fire({});
}

QString MarsgramBackupName() {
	return QDate::currentDate().toString(u"'backup_'dd_MM_yyyy'.mrsgrm'"_q);
}

QByteArray ExportMarsgramSettings(Session session) {
	return QJsonDocument(Snapshot(session)).toJson(QJsonDocument::Compact);
}

bool ValidMarsgramBackup(const QByteArray &bytes) {
	return !Parse(bytes).isEmpty();
}

void ImportMarsgramSettings(Session session, const QByteArray &bytes) {
	const auto data = Parse(bytes);
	if (!data.isEmpty()) {
		Apply(session, data);
		MarsgramSettingsChanged(session);
	}
}

bool MarsgramWeeklyBackup(Session session) {
	return App().settings().readPref<quint64>(kWeekly) == session->uniqueId();
}

void SetMarsgramWeeklyBackup(Session session, bool enabled) {
	if (enabled) {
		App().settings().writePref<quint64>(kWeekly, session->uniqueId());
		CheckBackup(session);
	} else if (MarsgramWeeklyBackup(session)) {
		App().settings().clearPref(kWeekly);
	}
	State().changed.fire({});
}

QDateTime MarsgramLastBackup(Session session) {
	const auto time = session->local().readPref<QByteArray>(kLast).toLongLong();
	return time ? QDateTime::fromSecsSinceEpoch(time) : QDateTime();
}

void BackupMarsgramNow(Session session, Fn<void(bool)> done) {
	Send(session, false, std::move(done));
}

} // namespace Core
