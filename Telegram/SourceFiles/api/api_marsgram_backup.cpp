#include "api/api_marsgram_backup.h"

#include "apiwrap.h"
#include "base/random.h"
#include "core/marsgram_settings.h"
#include "data/data_histories.h"
#include "data/data_session.h"
#include "main/main_session.h"

#include <QtCore/QCryptographicHash>

namespace Api {

void SendMarsgramBackup(
		not_null<Main::Session*> session,
		const QString &name,
		const QByteArray &content,
		bool automatic,
		Fn<void(bool)> done) {
	if (!Core::ValidMarsgramBackup(content)) {
		done(false);
		return;
	}
	const auto id = base::RandomValue<uint64>();
	const auto api = &session->api();
	const auto failed = [=](const MTP::Error &) { done(false); };
	// The size limit keeps the whole backup within one upload part.
	api->request(MTPupload_SaveFilePart(
		MTP_long(id),
		MTP_int(0),
		MTP_bytes(content)
	)).done([=](const MTPBool &result) {
		if (!mtpIsTrue(result)
			|| (automatic && !Core::MarsgramWeeklyBackup(session))) {
			done(false);
			return;
		}
		const auto hash = QCryptographicHash::hash(
			content,
			QCryptographicHash::Md5);
		const auto file = MTP_inputFile(
			MTP_long(id),
			MTP_int(1),
			MTP_string(name),
			MTP_bytes(hash.toHex()));
		const auto attributes = QVector<MTPDocumentAttribute>(
			1,
			MTP_documentAttributeFilename(MTP_string(name)));
		const auto media = MTP_inputMediaUploadedDocument(
			MTP_flags(0),
			file,
			MTPInputFile(),
			MTP_string("application/octet-stream"),
			MTP_vector<MTPDocumentAttribute>(attributes),
			MTP_vector<MTPInputDocument>(),
			MTPInputPhoto(),
			MTP_int(0),
			MTP_int(0));
		api->request(MTPmessages_SendMedia(
			MTP_flags(0),
			MTP_inputPeerSelf(),
			MTPInputReplyTo(),
			media,
			MTP_string(""),
			MTP_long(base::RandomValue<uint64>()),
			MTPReplyMarkup(),
			MTP_vector<MTPMessageEntity>(),
			MTPint(),
			MTPint(),
			MTPInputPeer(),
			MTPInputQuickReplyShortcut(),
			MTPlong(),
			MTPlong(),
			MTPSuggestedPost()
		)).done([=](const MTPUpdates &updates) {
			api->applyUpdates(updates);
			if (updates.type() == mtpc_updateShortSentMessage) {
				auto &data = session->data();
				data.histories().requestDialogEntry(
					data.history(session->userPeerId()));
			}
			done(true);
		}).fail(failed).send();
	}).fail(failed).send();
}

} // namespace Api
