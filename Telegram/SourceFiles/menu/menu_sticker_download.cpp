/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "menu/menu_sticker_download.h"

#include "base/base_file_utilities.h"
#include "base/call_delayed.h"
#include "chat_helpers/compose/compose_show.h"
#include "core/application.h"
#include "core/file_utilities.h"
#include "data/data_document.h"
#include "data/data_document_media.h"
#include "data/data_session.h"
#include "ffmpeg/ffmpeg_frame_generator.h"
#include "lang/lang_keys.h"
#include "lottie/lottie_frame_generator.h"
#include "main/main_session.h"
#include "media/media_video_encode.h"
#include "platform/platform_file_utilities.h"
#include "ui/image/image_prepare.h"
#include "ui/widgets/menu/menu_add_action_callback.h"
#include "ui/widgets/popup_menu.h"
#include "styles/style_menu_icons.h"
#include "styles/style_widgets.h"

#include <crl/crl_async.h>
#include <crl/crl_on_main.h>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtGui/QImage>

namespace Menu {
namespace {

constexpr auto kDefaultStickerSide = 512;

enum class Format : uchar {
	Webp,
	WebpToPng,
	Tgs,
	TgsToJson,
	TgsToPng,
	Webm,
	WebmToPng,
	WebmToMp4,
};

struct FormatSpec {
	Format format = Format::Webp;
	QString label;
	QString extension;
	QString filter;
};

struct SourceData {
	QByteArray bytes;
	QString path;

	[[nodiscard]] bool empty() const {
		return bytes.isEmpty() && path.isEmpty();
	}
};

struct PendingDownload {
	std::shared_ptr<Data::DocumentMedia> media;
	rpl::lifetime lifetime;
	bool finished = false;
};

[[nodiscard]] std::vector<FormatSpec> FormatsForSticker(StickerType type) {
	const auto all = FileDialog::AllFilesFilter();
	switch (type) {
	case StickerType::Webp:
		return {
			{
				.format = Format::Webp,
				.label = tr::lng_marsgram_sticker_download_webp(tr::now),
				.extension = u"webp"_q,
				.filter = u"WebP Image (*.webp);;"_q + all,
			},
			{
				.format = Format::WebpToPng,
				.label = tr::lng_marsgram_sticker_download_png(tr::now),
				.extension = u"png"_q,
				.filter = u"PNG Image (*.png);;"_q + all,
			},
		};
	case StickerType::Tgs:
		return {
			{
				.format = Format::Tgs,
				.label = tr::lng_marsgram_sticker_download_tgs(tr::now),
				.extension = u"tgs"_q,
				.filter = u"Telegram Sticker (*.tgs);;"_q + all,
			},
			{
				.format = Format::TgsToJson,
				.label = tr::lng_marsgram_sticker_download_json(tr::now),
				.extension = u"json"_q,
				.filter = u"JSON File (*.json);;"_q + all,
			},
			{
				.format = Format::TgsToPng,
				.label = tr::lng_marsgram_sticker_download_png_frame(
					tr::now),
				.extension = u"png"_q,
				.filter = u"PNG Image (*.png);;"_q + all,
			},
		};
	case StickerType::Webm:
		return {
			{
				.format = Format::Webm,
				.label = tr::lng_marsgram_sticker_download_webm(tr::now),
				.extension = u"webm"_q,
				.filter = u"WebM Video (*.webm);;"_q + all,
			},
			{
				.format = Format::WebmToPng,
				.label = tr::lng_marsgram_sticker_download_png_frame(
					tr::now),
				.extension = u"png"_q,
				.filter = u"PNG Image (*.png);;"_q + all,
			},
			{
				.format = Format::WebmToMp4,
				.label = tr::lng_marsgram_sticker_download_mp4(tr::now),
				.extension = u"mp4"_q,
				.filter = u"MP4 Video (*.mp4);;"_q + all,
			},
		};
	}
	return {};
}

[[nodiscard]] QString DefaultFileName(
		not_null<DocumentData*> document,
		const QString &extension) {
	const auto raw = QFileInfo(document->filename().trimmed()).fileName();
	const auto rawBase = QFileInfo(raw).completeBaseName().trimmed();
	if (!rawBase.isEmpty()) {
		const auto sanitized = base::FileNameFromUserString(rawBase);
		if (!sanitized.isEmpty()) {
			return sanitized + u'.' + extension;
		}
	}
	return u"sticker_%1.%2"_q.arg(document->id).arg(extension);
}

[[nodiscard]] SourceData ExtractSource(
		not_null<DocumentData*> document,
		const std::shared_ptr<Data::DocumentMedia> &media) {
	auto cached = media->bytes();
	if (!cached.isEmpty()) {
		return { .bytes = std::move(cached) };
	}
	const auto &location = document->location(true);
	if (location.accessEnable()) {
		auto file = QFile(location.name());
		auto bytes = file.open(QIODevice::ReadOnly)
			? file.readAll()
			: QByteArray();
		location.accessDisable();
		if (!bytes.isEmpty()) {
			return { .bytes = std::move(bytes) };
		}
	}
	auto path = document->filepath(true);
	if (!path.isEmpty()) {
		return { .path = std::move(path) };
	}
	return {};
}

[[nodiscard]] QByteArray ReadSourceBytes(const SourceData &source) {
	if (!source.bytes.isEmpty()) {
		return source.bytes;
	}
	if (source.path.isEmpty()) {
		return {};
	}
	auto file = QFile(source.path);
	return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

[[nodiscard]] bool WriteBytesToFile(
		const QString &path,
		const QByteArray &bytes) {
	if (bytes.isEmpty()) {
		return false;
	}
	auto file = QFile(path);
	if (!file.open(QIODevice::WriteOnly)
		|| file.write(bytes) != bytes.size()
		|| !file.flush()) {
		return false;
	}
	file.close();
	return true;
}

[[nodiscard]] bool SavePngToFile(const QString &path, const QImage &image) {
	if (image.isNull()) {
		return false;
	}
	auto file = QFile(path);
	if (!file.open(QIODevice::WriteOnly)
		|| !image.save(&file, "PNG")
		|| !file.flush()) {
		return false;
	}
	file.close();
	return true;
}

[[nodiscard]] bool IsGzipped(const QByteArray &bytes) {
	return (bytes.size() >= 2)
		&& (uchar(bytes[0]) == 0x1F)
		&& (uchar(bytes[1]) == 0x8B);
}

[[nodiscard]] bool ConvertAndSave(
		const SourceData &source,
		QSize dimensions,
		Format format,
		const QString &targetPath) {
	const auto renderSize = dimensions.isEmpty()
		? QSize(kDefaultStickerSide, kDefaultStickerSide)
		: dimensions;
	switch (format) {
	case Format::Webp:
	case Format::Tgs:
	case Format::Webm:
		return WriteBytesToFile(targetPath, ReadSourceBytes(source));
	case Format::WebpToPng: {
		const auto read = Images::Read({
			.path = source.bytes.isEmpty() ? source.path : QString(),
			.content = source.bytes,
		});
		return SavePngToFile(targetPath, read.image);
	}
	case Format::TgsToJson: {
		const auto bytes = ReadSourceBytes(source);
		if (bytes.isEmpty()) {
			return false;
		}
		const auto json = Images::UnpackGzip(bytes);
		if (json.isEmpty() || IsGzipped(json)) {
			return false;
		}
		return WriteBytesToFile(targetPath, json);
	}
	case Format::TgsToPng: {
		const auto bytes = ReadSourceBytes(source);
		if (bytes.isEmpty()) {
			return false;
		}
		auto generator = Lottie::FrameGenerator(bytes);
		const auto frame = generator.renderNext(
			{},
			renderSize,
			Qt::KeepAspectRatio);
		return SavePngToFile(targetPath, frame.image);
	}
	case Format::WebmToPng: {
		auto generator = !source.bytes.isEmpty()
			? std::make_unique<FFmpeg::FrameGenerator>(source.bytes)
			: std::make_unique<FFmpeg::FrameGenerator>(source.path);
		const auto frame = generator->renderNext(
			{},
			renderSize,
			Qt::KeepAspectRatio);
		return SavePngToFile(targetPath, frame.image);
	}
	case Format::WebmToMp4: {
		const auto encoded = Media::Encode::Run({
			.source = Media::Encode::VideoSource{
				.path = source.bytes.isEmpty() ? source.path : QString(),
				.bytes = source.bytes,
				.mode = Media::Encode::VideoSource::Mode::Mp4,
				.removeAudio = true,
				.canvas = Media::Encode::CanvasBackground{
					.top = QColor(0, 0, 0),
					.bottom = QColor(0, 0, 0),
				},
			},
		});
		return WriteBytesToFile(targetPath, encoded.bytes);
	}
	}
	return false;
}

void ShowErrorToast(
		const std::shared_ptr<ChatHelpers::Show> &show,
		const QString &text) {
	if (show && show->valid()) {
		show->showToast(text);
	}
}

void SaveLoadedSource(
		std::shared_ptr<ChatHelpers::Show> show,
		not_null<Main::Session*> session,
		SourceData source,
		QSize dimensions,
		Format format,
		QString targetPath) {
	const auto weak = base::make_weak(session);
	crl::async([
		show = std::move(show),
		weak,
		source = std::move(source),
		dimensions,
		format,
		targetPath = std::move(targetPath)
	]() mutable {
		const auto ok = ConvertAndSave(source, dimensions, format, targetPath);
		crl::on_main(weak, [
			show = std::move(show),
			targetPath = std::move(targetPath),
			ok
		] {
			if (ok) {
				Platform::File::PostprocessDownloaded(
					QFileInfo(targetPath).absoluteFilePath());
			} else {
				ShowErrorToast(
					show,
					tr::lng_marsgram_sticker_download_save_error(tr::now));
			}
		});
	});
}

void DownloadAndSave(
		std::shared_ptr<ChatHelpers::Show> show,
		not_null<DocumentData*> document,
		Data::FileOrigin origin,
		Format format,
		QString targetPath) {
	if (document->isNull()) {
		ShowErrorToast(
			show,
			tr::lng_marsgram_sticker_download_load_error(tr::now));
		return;
	}
	const auto session = &document->session();
	const auto dimensions = document->dimensions;
	auto media = document->createMediaView();
	auto ready = ExtractSource(document, media);
	if (!ready.empty()) {
		SaveLoadedSource(
			std::move(show),
			session,
			std::move(ready),
			dimensions,
			format,
			std::move(targetPath));
		return;
	}

	const auto pending = std::make_shared<PendingDownload>();
	pending->media = std::move(media);
	const auto resolvedOrigin = origin ? origin : document->stickerSetOrigin();

	const auto finish = [=](SourceData source) {
		if (pending->finished) {
			return;
		}
		const auto hold = pending;
		pending->finished = true;
		pending->lifetime.destroy();
		pending->media = nullptr;
		if (!source.empty()) {
			SaveLoadedSource(
				show,
				session,
				std::move(source),
				dimensions,
				format,
				targetPath);
		} else {
			ShowErrorToast(
				show,
				tr::lng_marsgram_sticker_download_load_error(tr::now));
		}
	};

	document->owner().documentLoadProgress(
	) | rpl::filter([=](not_null<DocumentData*> updated) {
		return (updated == document);
	}) | rpl::on_next([=] {
		auto source = ExtractSource(document, pending->media);
		if (!source.empty()) {
			finish(std::move(source));
		} else if (!document->loading()) {
			finish({});
		}
	}, pending->lifetime);

	document->save(resolvedOrigin, QString(), LoadFromCloudOrLocal, false);
	if (!pending->finished) {
		auto source = ExtractSource(document, pending->media);
		if (!source.empty()) {
			finish(std::move(source));
		} else if (!document->loading()) {
			finish({});
		}
	}
}

void StartFormatDownload(
		std::shared_ptr<ChatHelpers::Show> show,
		not_null<DocumentData*> document,
		Data::FileOrigin origin,
		FormatSpec spec) {
	const auto session = &document->session();
	const auto initialName = DefaultFileName(document, spec.extension);
	FileDialog::GetWritePath(
		Core::App().getFileDialogParent(),
		tr::lng_marsgram_sticker_download_save_title(tr::now),
		spec.filter,
		initialName,
		crl::guard(session, [=](QString &&result) {
			if (!result.isEmpty()) {
				DownloadAndSave(
					show,
					document,
					origin,
					spec.format,
					std::move(result));
			}
		}));
}

} // namespace

void AddDownloadStickerAction(
		const Ui::Menu::MenuCallback &addAction,
		std::shared_ptr<ChatHelpers::Show> show,
		not_null<DocumentData*> document,
		Data::FileOrigin origin,
		const style::icon *icon) {
	const auto sticker = document->sticker();
	if (!sticker || document->isNull()) {
		return;
	}
	const auto formats = FormatsForSticker(sticker->type);
	if (formats.empty()) {
		return;
	}
	const auto session = &document->session();
	const auto delay = st::defaultDropdownMenu.menu.ripple.hideDuration;
	addAction({
		.text = tr::lng_marsgram_sticker_download(tr::now),
		.icon = icon ? icon : &st::menuIconDownload,
		.fillSubmenu = [=](not_null<Ui::PopupMenu*> submenu) {
			for (const auto &spec : formats) {
				submenu->addAction(
					spec.label,
					base::fn_delayed(delay, session, [=] {
						StartFormatDownload(show, document, origin, spec);
					}));
			}
		},
		.submenuSt = &st::defaultPopupMenu,
	});
}

} // namespace Menu
