/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "data/data_star_gift.h"

#include "api/api_premium.h"
#include "apiwrap.h"
#include "data/data_document.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history_item_helpers.h"
#include "lang/lang_keys.h"
#include "lang/lang_tag.h"
#include "main/main_session.h"
#include "ui/chat/chat_style.h"
#include "ui/controls/ton_common.h"
#include "ui/text/text_utilities.h"

#include "styles/style_credits.h"
#include "core/application.h"
#include "scheme.h"

#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonArray>
#include <QtCore/QFile>

namespace Data {
namespace {

constexpr auto kMyGiftsPerPage = 50;
constexpr auto kResaleGiftsPerPage = 50;
constexpr auto kCraftGiftsPerPage = 50;
constexpr auto kBasisPointsInOne = int64(10'000);

[[nodiscard]] MTPStarGiftAttributeId AttributeToTL(GiftAttributeId id) {
	switch (id.type) {
	case GiftAttributeIdType::Backdrop:
		return MTP_starGiftAttributeIdBackdrop(
			MTP_int(int32(uint32(id.value))));
	case GiftAttributeIdType::Model:
		return MTP_starGiftAttributeIdModel(MTP_long(id.value));
	case GiftAttributeIdType::Pattern:
		return MTP_starGiftAttributeIdPattern(MTP_long(id.value));
	}
	Unexpected("Invalid attribute id type");
}

[[nodiscard]] GiftAttributeId FromTL(const MTPStarGiftAttributeId &id) {
	return id.match([&](const MTPDstarGiftAttributeIdBackdrop &data) {
		return GiftAttributeId{
			.value = uint64(uint32(data.vbackdrop_id().v)),
			.type = GiftAttributeIdType::Backdrop,
		};
	}, [&](const MTPDstarGiftAttributeIdModel &data) {
		return GiftAttributeId{
			.value = data.vdocument_id().v,
			.type = GiftAttributeIdType::Model,
		};
	}, [&](const MTPDstarGiftAttributeIdPattern &data) {
		return GiftAttributeId{
			.value = data.vdocument_id().v,
			.type = GiftAttributeIdType::Pattern,
		};
	});
}

} // namespace

QString UniqueGiftName(const UniqueGift &gift) {
	return UniqueGiftName(gift.title, gift.number);
}

QString UniqueGiftName(const QString &title, int number) {
	return title + u" #"_q + Lang::FormatCountDecimal(number);
}

bool UniqueGiftOnSale(const UniqueGift &gift) {
	return (gift.starsForResale > 0) || (gift.nanoTonForResale > 0);
}

bool UniqueGiftOnchainPurchase(const UniqueGift &gift) {
	return gift.onchainSale && (gift.nanoTonForResale > 0);
}

QString UniqueGiftRarityText(UniqueGiftRarity type) {
	switch (type) {
	case UniqueGiftRarity::Uncommon:
		return tr::lng_gift_uncommon_tag(tr::now);
	case UniqueGiftRarity::Rare:
		return tr::lng_gift_rare_tag(tr::now);
	case UniqueGiftRarity::Epic:
		return tr::lng_gift_epic_tag(tr::now);
	case UniqueGiftRarity::Legendary:
		return tr::lng_gift_legendary_tag(tr::now);
	}
	return QString();
}

UniqueGiftRarityColors UniqueGiftRarityBadgeColors(UniqueGiftRarity type) {
	constexpr auto kBgOpacity = 0.15;
	const auto base = [&] {
		switch (type) {
		case UniqueGiftRarity::Uncommon: return QColor(0x40, 0xA9, 0x20);
		case UniqueGiftRarity::Rare: return QColor(0x11, 0xAA, 0xBE);
		case UniqueGiftRarity::Epic: return QColor(0x95, 0x5C, 0xDB);
		case UniqueGiftRarity::Legendary: return QColor(0xBF, 0x76, 0x00);
		}
		Unexpected("Invalid rarity type.");
	}();
	auto bg = base;
	bg.setAlphaF(kBgOpacity);
	return { bg, base };
}

QString UniqueGiftAttributeText(const UniqueGiftAttribute &attribute) {
	const auto type = attribute.rarityType();
	if (type != UniqueGiftRarity::Default) {
		return UniqueGiftRarityText(type);
	}
	const auto permille = attribute.rarityPermille();
	return (permille > 0)
		? (QString::number(permille / 10.) + '%')
		: u"< 0.1%"_q;
}

bool UniqueGiftAttributeHasSpecialRarity(const UniqueGiftAttribute &attribute) {
	return attribute.rarityType() != UniqueGiftRarity::Default;
}

CreditsAmount UniqueGiftResaleStars(const UniqueGift &gift) {
	return CreditsAmount(gift.starsForResale);
}

CreditsAmount UniqueGiftResaleTon(const UniqueGift &gift) {
	return CreditsAmount(
		gift.nanoTonForResale / Ui::kNanosInOne,
		gift.nanoTonForResale % Ui::kNanosInOne,
		CreditsType::Ton);
}

CreditsAmount UniqueGiftResaleAsked(const UniqueGift &gift) {
	return UniqueGiftResaleBuyTon(gift, gift.onchainSale || gift.fixedSale)
		? UniqueGiftResaleTon(gift)
		: UniqueGiftResaleStars(gift);
}

bool UniqueGiftResaleBuyTon(const UniqueGift &gift, bool preferTon) {
	return (gift.nanoTonForResale > 0)
		&& (gift.onlyAcceptTon
			|| preferTon
			|| (gift.starsForResale <= 0));
}

std::optional<int64> PriceAfterSaleFee(
		int64 price,
		std::optional<int> feeBps) {
	if (price < 0
		|| !feeBps
		|| *feeBps < 0
		|| *feeBps > kBasisPointsInOne) {
		return std::nullopt;
	}
	const auto bps = int64(*feeBps);
	const auto fee = (price / kBasisPointsInOne) * bps
		+ (price % kBasisPointsInOne) * bps / kBasisPointsInOne;
	return price - fee;
}

int64 GiftDisplayNanos(int64 nanos) {
	// Keep leading fractional zeroes when there is no nonzero prefix.
	constexpr auto kFourZeroes = 10'000;
	for (auto place = Ui::kNanosInOne; place > kFourZeroes; place /= 10) {
		const auto tail = nanos % place;
		if ((nanos / place != 0) && std::abs(tail) < place / kFourZeroes) {
			return nanos - tail;
		}
	}
	return nanos;
}

QString FormatGiftGramAmount(int64 nanos) {
	return Ui::FormatTonAmount(GiftDisplayNanos(nanos)).full;
}

QString FormatGiftGramAmountWithUnit(int64 nanos) {
	return PrepareGramAmountText(GiftDisplayNanos(nanos));
}

TextWithEntities FormatGiftResaleStars(const UniqueGift &gift) {
	return Ui::Text::IconEmoji(
		&st::starIconEmoji
	).append(Lang::FormatCountDecimal(gift.starsForResale));
}

TextWithEntities FormatGiftResaleTon(int64 nanos) {
	return Ui::Text::IconEmoji(
		&st::tonIconEmoji
	).append(FormatGiftGramAmount(nanos));
}

TextWithEntities FormatGiftResaleTon(const UniqueGift &gift) {
	return FormatGiftResaleTon(gift.nanoTonForResale);
}

TextWithEntities FormatGiftResaleAsked(const UniqueGift &gift) {
	return UniqueGiftResaleAsked(gift).ton()
		? FormatGiftResaleTon(gift)
		: FormatGiftResaleStars(gift);
}

// WHY: each parse allocates the gift's shared parts anew, so the served
// values are compared; what only a later request fills in, like transfer
// dates, is left out, or a box enriching the gift would rebuild its row.
bool SameServedStarGift(const StarGift &a, const StarGift &b) {
	Expects(a.unique != nullptr);
	Expects(b.unique != nullptr);

	const auto served = [](const StarGift &gift) {
		const auto &unique = *gift.unique;
		const auto &details = unique.originalDetails;
		return std::tie(
			gift.id,
			gift.document,
			gift.releasedBy,
			gift.limitedLeft,
			gift.limitedCount,
			unique.id,
			unique.initialGiftId,
			unique.slug,
			unique.title,
			unique.number,
			unique.giftAddress,
			unique.ownerAddress,
			unique.ownerName,
			unique.ownerId,
			unique.hostId,
			unique.releasedBy,
			unique.themeUser,
			unique.nanoTonForResale,
			unique.nanoTonMinOffer,
			unique.starsForResale,
			unique.starsMinOffer,
			unique.feeBps,
			unique.craftChancePermille,
			unique.onlyAcceptTon,
			unique.canBeTheme,
			unique.crafted,
			unique.burned,
			unique.onchainSale,
			unique.fixedSale,
			unique.mySale,
			unique.model,
			unique.pattern,
			unique.backdrop,
			details.senderId,
			details.recipientId,
			details.date,
			details.message);
	};
	const auto value = [](const UniqueGiftValue &data) {
		return std::tie(data.currency, data.valuePrice, data.valuePriceUsd);
	};
	const auto same = [](const auto &was, const auto &now, auto key) {
		return (!was || !now) ? (!was && !now) : (key(*was) == key(*now));
	};
	return (served(a) == served(b))
		&& (a.resellTonOnly == b.resellTonOnly)
		&& (a.requirePremium == b.requirePremium)
		&& same(a.unique->value, b.unique->value, value)
		&& same(a.unique->peerColor, b.unique->peerColor, std::identity());
}

GiftAttributeId IdFor(const UniqueGiftBackdrop &value) {
	return {
		.value = uint64(uint32(value.id)),
		.type = GiftAttributeIdType::Backdrop,
	};
}

GiftAttributeId IdFor(const UniqueGiftModel &value) {
	return {
		.value = value.document->id,
		.type = GiftAttributeIdType::Model,
	};
}

GiftAttributeId IdFor(const UniqueGiftPattern &value) {
	return {
		.value = value.document->id,
		.type = GiftAttributeIdType::Pattern,
	};
}

rpl::producer<MyGiftsDescriptor> PeerUniqueGiftsSlice(
		not_null<PeerData*> peer,
		MyUniqueType type,
		QString offset) {
	return [=](auto consumer) {
		using Flag = MTPpayments_GetSavedStarGifts::Flag;
		const auto session = &peer->session();
		const auto requestId = session->api().request(
			MTPpayments_GetSavedStarGifts(
			MTP_flags(Flag::f_exclude_upgradable
				| Flag::f_exclude_unupgradable
				| Flag::f_exclude_unlimited
				| ((type == MyUniqueType::OnlyOwned)
					? Flag::f_exclude_hosted
					: Flag())),
			peer->input(),
			MTP_int(0), // collection_id
			MTP_string(offset),
			MTP_int(kMyGiftsPerPage)
		)).done([=](const MTPpayments_SavedStarGifts &result) {
			auto gifts = MyGiftsDescriptor();
			const auto &data = result.data();
			if (const auto next = data.vnext_offset()) {
				gifts.offset = qs(*next);
			}

			const auto owner = &session->data();
			owner->processUsers(data.vusers());
			owner->processChats(data.vchats());

			gifts.list.reserve(data.vgifts().v.size());
			for (const auto &gift : data.vgifts().v) {
				if (auto parsed = Api::FromTL(peer, gift)) {
					gifts.list.push_back(std::move(*parsed));
				}
			}
			consumer.put_next(std::move(gifts));
			consumer.put_done();
		}).fail([=] {
			consumer.put_next({});
			consumer.put_done();
		}).send();

		auto lifetime = rpl::lifetime();
		lifetime.add([=] { session->api().request(requestId).cancel(); });
		return lifetime;
	};
}

rpl::producer<MyGiftsDescriptor> MyUniqueGiftsSlice(
		not_null<Main::Session*> session,
		MyUniqueType type,
		QString offset) {
	return PeerUniqueGiftsSlice(session->user(), type, offset);
}

rpl::producer<ResaleGiftsDescriptor> ResaleGiftsSlice(
		not_null<Main::Session*> session,
		uint64 giftId,
		ResaleGiftsFilter filter,
		QString offset) {
	return [=](auto consumer) {
		using Flag = MTPpayments_GetResaleStarGifts::Flag;
		const auto requestId = session->api().request(
			MTPpayments_GetResaleStarGifts(
				MTP_flags(Flag::f_attributes_hash
					| ((filter.sort == ResaleGiftsSort::Price)
						? Flag::f_sort_by_price
						: (filter.sort == ResaleGiftsSort::Number)
						? Flag::f_sort_by_num
						: Flag())
					| (filter.attributes.empty()
						? Flag()
						: Flag::f_attributes)
					| (filter.forCraft ? Flag::f_for_craft : Flag())
					| (filter.starsOnly ? Flag::f_stars_only : Flag())
					| (filter.tonOnly ? Flag::f_ton_only : Flag())
					| ((filter.fragmentOnly && !filter.forCraft)
						? Flag::f_fragment_only
						: Flag())),
				MTP_long(filter.attributesHash),
				MTP_long(giftId),
				MTP_vector_from_range(filter.attributes
					| ranges::views::transform(AttributeToTL)),
				MTP_string(offset),
				MTP_int(kResaleGiftsPerPage)
			)).done([=](const MTPpayments_ResaleStarGifts &result) {
			const auto &data = result.data();
			session->data().processUsers(data.vusers());
			session->data().processChats(data.vchats());

			auto info = ResaleGiftsDescriptor{
				.giftId = giftId,
				.offset = qs(data.vnext_offset().value_or_empty()),
				.count = data.vcount().v,
			};
			const auto &list = data.vgifts().v;
			info.list.reserve(list.size());
			for (const auto &entry : list) {
				if (auto gift = Api::FromTL(session, entry)) {
					info.list.push_back(std::move(*gift));
				}
			}
			info.attributesHash = data.vattributes_hash().value_or_empty();
			const auto &attributes = data.vattributes()
				? data.vattributes()->v
				: QVector<MTPStarGiftAttribute>();
			const auto &counters = data.vcounters()
				? data.vcounters()->v
				: QVector<MTPStarGiftAttributeCounter>();
			auto counts = base::flat_map<GiftAttributeId, int>();
			counts.reserve(counters.size());
			for (const auto &counter : counters) {
				const auto &data = counter.data();
				counts.emplace(FromTL(data.vattribute()), data.vcount().v);
			}
			const auto count = [&](GiftAttributeId id) {
				const auto i = counts.find(id);
				return i != end(counts) ? i->second : 0;
			};
			info.models.reserve(attributes.size());
			info.patterns.reserve(attributes.size());
			info.backdrops.reserve(attributes.size());
			for (const auto &attribute : attributes) {
				attribute.match([&](const MTPDstarGiftAttributeModel &data) {
					const auto parsed = Api::FromTL(session, data);
					info.models.push_back({ parsed, count(IdFor(parsed)) });
				}, [&](const MTPDstarGiftAttributePattern &data) {
					const auto parsed = Api::FromTL(session, data);
					info.patterns.push_back({ parsed, count(IdFor(parsed)) });
				}, [&](const MTPDstarGiftAttributeBackdrop &data) {
					const auto parsed = Api::FromTL(data);
					info.backdrops.push_back({ parsed, count(IdFor(parsed)) });
				}, [](const MTPDstarGiftAttributeOriginalDetails &data) {
				});
			}
			consumer.put_next(std::move(info));
			consumer.put_done();
		}).fail([=](const MTP::Error &error) {
			consumer.put_next({});
			consumer.put_done();
		}).send();

		auto lifetime = rpl::lifetime();
		lifetime.add([=] { session->api().request(requestId).cancel(); });
		return lifetime;
	};
}

rpl::producer<CraftGiftsDescriptor> CraftGiftsSlice(
		not_null<Main::Session*> session,
		uint64 giftId,
		QString offset) {
	return [=](auto consumer) {
		const auto requestId = session->api().request(
			MTPpayments_GetCraftStarGifts(
				MTP_long(giftId),
				MTP_string(offset),
				MTP_int(kCraftGiftsPerPage))
		).done([=](const MTPpayments_SavedStarGifts &result) {
			const auto user = session->user();
			const auto owner = &session->data();
			const auto &data = result.data();
			owner->processUsers(data.vusers());
			owner->processChats(data.vchats());

			auto info = CraftGiftsDescriptor{
				.giftId = giftId,
				.offset = qs(data.vnext_offset().value_or_empty()),
				.count = data.vcount().v,
			};
			info.list.reserve(data.vgifts().v.size());
			for (const auto &gift : data.vgifts().v) {
				if (auto parsed = Api::FromTL(user, gift)) {
					info.list.push_back(std::move(*parsed));
				}
			}
			consumer.put_next(std::move(info));
			consumer.put_done();
		}).fail([=](const MTP::Error &error) {
			consumer.put_next({});
			consumer.put_done();
		}).send();

		auto lifetime = rpl::lifetime();
		lifetime.add([=] { session->api().request(requestId).cancel(); });
		return lifetime;
	};
}

const auto kHiddenGiftsFile = u"tdata/hidden_star_gifts.json"_q;

[[nodiscard]] std::vector<CustomHiddenGiftRecord> DefaultHiddenGiftRecords() {
	return {
		{
			.id = 6046178578163303744ULL,
			.stars = 50,
			.title = "Birthday Cake",
			.emoji = "🎂",
			.docId = 5470095490924191907ULL,
			.accessHash = 9271737543887621808ULL,
			.fileRef = QByteArray::fromHex("006a9f09e443586371441b443372167333b3e29116"),
		},
		{
			.id = 5974210632977745012ULL,
			.stars = 50,
			.title = "Teddy Bear",
			.emoji = "🧸",
			.docId = 5398092984136802109ULL,
			.accessHash = 8365473602937744004ULL,
			.fileRef = QByteArray::fromHex("006a9f09e4cc8d2bd0b5c52a321e58bd2266361d0b"),
		},
		{
			.id = 5969796561943660080ULL,
			.stars = 50,
			.title = "Easter Bear",
			.emoji = "🎁",
			.docId = 5474546992598264488ULL,
			.accessHash = 6908727397321479847ULL,
			.fileRef = QByteArray::fromHex("006a9fb02eccfd4cca910ee23e2f0d2ecbd70cf3cc"),
		},
		{
			.id = 6026193266406327981ULL,
			.stars = 50,
			.title = "Football Bear",
			.emoji = "🎁",
			.docId = 5474546992598264488ULL,
			.accessHash = 6908727397321479847ULL,
			.fileRef = QByteArray::fromHex("006a9fb02eccfd4cca910ee23e2f0d2ecbd70cf3cc"),
		},
		{
			.id = 5913351908466098791ULL,
			.stars = 100,
			.title = "Gift 100",
			.emoji = "🎁",
			.docId = 5337156215774410299ULL,
			.accessHash = 2998956640493171867ULL,
		},
		{
			.id = 5933770397739647689ULL,
			.stars = 200,
			.title = "Gift 200",
			.emoji = "🎁",
			.docId = 5359586167081690789ULL,
			.accessHash = 8865644115213573293ULL,
		},
		{
			.id = 5872744075014177223ULL,
			.stars = 500,
			.title = "Gift 500",
			.emoji = "🎁",
			.docId = 5294474226651129609ULL,
			.accessHash = 6920495432894180571ULL,
		},
	};
}

[[nodiscard]] std::vector<CustomHiddenGiftRecord> LoadHiddenGiftsFromDisk() {
	const auto path = cWorkingDir() + kHiddenGiftsFile;
	auto file = QFile(path);
	if (!file.open(QIODevice::ReadOnly)) {
		return DefaultHiddenGiftRecords();
	}
	const auto doc = QJsonDocument::fromJson(file.readAll());
	if (!doc.isArray()) {
		return DefaultHiddenGiftRecords();
	}
	auto result = std::vector<CustomHiddenGiftRecord>();
	for (const auto &val : doc.array()) {
		if (!val.isObject()) {
			continue;
		}
		const auto obj = val.toObject();
		bool ok = false;
		const auto id = obj.value("id").toString().toULongLong(&ok);
		if (!ok || !id) {
			continue;
		}
		result.push_back(CustomHiddenGiftRecord{
			.id = id,
			.stars = obj.value("stars").toInt(50),
			.title = obj.value("title").toString(),
			.emoji = obj.value("emoji").toString(u"🎁"_q),
			.docId = obj.value("doc_id").toString().toULongLong(),
			.accessHash = obj.value("access_hash").toString().toULongLong(),
			.fileRef = QByteArray::fromHex(obj.value("file_ref").toString().toLatin1()),
		});
	}
	for (const auto &def : DefaultHiddenGiftRecords()) {
		const auto it = ranges::find(result, def.id, &CustomHiddenGiftRecord::id);
		if (it == end(result)) {
			result.push_back(def);
		} else {
			if (it->title.isEmpty()) it->title = def.title;
			if (it->emoji.isEmpty()) it->emoji = def.emoji;
			if (!it->docId && def.docId) {
				it->docId = def.docId;
				it->accessHash = def.accessHash;
				it->fileRef = def.fileRef;
			}
			if (it->fileRef.isEmpty() && !def.fileRef.isEmpty()) {
				it->fileRef = def.fileRef;
			}
		}
	}
	return result;
}

void SaveHiddenGiftsToDisk(const std::vector<CustomHiddenGiftRecord> &list) {
	const auto path = cWorkingDir() + kHiddenGiftsFile;
	QDir().mkpath(QFileInfo(path).absolutePath());
	auto arr = QJsonArray();
	for (const auto &item : list) {
		auto obj = QJsonObject();
		obj.insert("id", QString::number(item.id));
		obj.insert("stars", int(item.stars));
		if (!item.title.isEmpty()) obj.insert("title", item.title);
		if (!item.emoji.isEmpty()) obj.insert("emoji", item.emoji);
		if (item.docId) obj.insert("doc_id", QString::number(item.docId));
		if (item.accessHash) obj.insert("access_hash", QString::number(item.accessHash));
		if (!item.fileRef.isEmpty()) obj.insert("file_ref", QString::fromLatin1(item.fileRef.toHex()));
		arr.append(obj);
	}
	auto file = QFile(path);
	if (file.open(QIODevice::WriteOnly)) {
		file.write(QJsonDocument(arr).toJson(QJsonDocument::Indented));
	}
}

[[nodiscard]] not_null<DocumentData*> MakeGiftStickerDocument(
		not_null<Main::Session*> session,
		uint64 docId,
		uint64 accessHash,
		const QByteArray &fileRef,
		const QString &emoji) {
	auto attrs = QVector<MTPDocumentAttribute>();
	attrs.push_back(MTP_documentAttributeImageSize(MTP_int(512), MTP_int(512)));
	attrs.push_back(MTP_documentAttributeCustomEmoji(
		MTP_flags(0),
		MTP_string(emoji.isEmpty() ? u"🎁"_q : emoji),
		MTP_inputStickerSetID(
			MTP_long(7173162320003092ULL),
			MTP_long(13910793620815745279ULL))));
	attrs.push_back(MTP_documentAttributeFilename(MTP_string("AnimatedSticker.tgs")));

	auto thumbs = QVector<MTPPhotoSize>();
	thumbs.push_back(MTP_photoSize(
		MTP_string("m"),
		MTP_int(128),
		MTP_int(128),
		MTP_int(6000)));

	const auto tlDoc = MTP_document(
		MTP_flags(MTPDdocument::Flag::f_thumbs),
		MTP_long(docId ? docId : 5474546992598264488ULL),
		MTP_long(accessHash ? accessHash : 6908727397321479847ULL),
		MTP_bytes(fileRef.isEmpty() ? QByteArray::fromHex("006a9fb02eccfd4cca910ee23e2f0d2ecbd70cf3cc") : fileRef),
		MTP_int(1786563437),
		MTP_string("application/x-tgsticker"),
		MTP_long(40000),
		MTP_vector<MTPPhotoSize>(thumbs),
		MTPVector<MTPVideoSize>(),
		MTP_int(2),
		MTP_vector<MTPDocumentAttribute>(attrs));

	return session->data().processDocument(tlDoc);
}

[[nodiscard]] Data::StarGift MakeHiddenStarGiftFromRecord(
		not_null<Main::Session*> session,
		const CustomHiddenGiftRecord &rec) {
	const auto doc = MakeGiftStickerDocument(
		session,
		rec.docId,
		rec.accessHash,
		rec.fileRef,
		rec.emoji);
	const auto stars = rec.stars ? rec.stars : 50;
	return Data::StarGift{
		.id = rec.id,
		.stars = stars,
		.starsConverted = int64(stars * 0.85),
		.document = doc,
		.resellTitle = rec.title,
	};
}

void RegisterDiscoveredStarGift(
		not_null<Main::Session*> session,
		const StarGift &gift) {
	if (gift.id == 0 || gift.unique) {
		return;
	}
	auto list = LoadHiddenGiftsFromDisk();
	const auto it = ranges::find(list, gift.id, &CustomHiddenGiftRecord::id);
	const auto sticker = gift.document ? gift.document->sticker() : nullptr;
	uint64 docId = 0;
	uint64 accessHash = 0;
	QByteArray fileRef;
	if (gift.document) {
		docId = gift.document->id;
		fileRef = gift.document->fileReference();
		const auto input = gift.document->mtpInput();
		input.match([&](const MTPDinputDocument &d) {
			accessHash = d.vaccess_hash().v;
		}, [](auto &&) {});
	}
	if (it == end(list)) {
		list.push_back(CustomHiddenGiftRecord{
			.id = gift.id,
			.stars = gift.stars ? gift.stars : 50,
			.title = gift.resellTitle,
			.emoji = sticker ? sticker->alt : u"🎁"_q,
			.docId = docId,
			.accessHash = accessHash,
			.fileRef = fileRef,
		});
		SaveHiddenGiftsToDisk(list);
	} else {
		bool updated = false;
		if (gift.stars && it->stars != gift.stars) {
			it->stars = gift.stars;
			updated = true;
		}
		if (!gift.resellTitle.isEmpty() && it->title != gift.resellTitle) {
			it->title = gift.resellTitle;
			updated = true;
		}
		if (gift.document) {
			if (!it->docId && docId) {
				it->docId = docId;
				it->accessHash = accessHash;
				updated = true;
			}
			if (it->fileRef.isEmpty() && !fileRef.isEmpty()) {
				it->fileRef = fileRef;
				updated = true;
			}
			if (sticker && !sticker->alt.isEmpty() && it->emoji != sticker->alt) {
				it->emoji = sticker->alt;
				updated = true;
			}
		}
		if (updated) {
			SaveHiddenGiftsToDisk(list);
		}
	}
}

void RegisterCustomHiddenGiftId(
		not_null<Main::Session*> session,
		uint64 id) {
	if (!id) {
		return;
	}
	auto list = LoadHiddenGiftsFromDisk();
	const auto it = ranges::find(list, id, &CustomHiddenGiftRecord::id);
	if (it == end(list)) {
		list.push_back(CustomHiddenGiftRecord{
			.id = id,
			.stars = 50,
			.title = QString("Gift #%1").arg(id),
			.emoji = u"🎁"_q,
		});
		SaveHiddenGiftsToDisk(list);
	}
}

std::vector<StarGift> HiddenStarGifts(
		not_null<Main::Session*> session,
		const base::flat_set<uint64> &activeStoreIds) {
	auto records = LoadHiddenGiftsFromDisk();
	auto result = std::vector<StarGift>();
	for (const auto &rec : records) {
		if (!activeStoreIds.contains(rec.id)) {
			result.push_back(MakeHiddenStarGiftFromRecord(session, rec));
		}
	}
	return result;
}

StarGift MakeCustomHiddenStarGift(
		not_null<Main::Session*> session,
		uint64 id) {
	const auto records = LoadHiddenGiftsFromDisk();
	for (const auto &rec : records) {
		if (rec.id == id) {
			return MakeHiddenStarGiftFromRecord(session, rec);
		}
	}
	CustomHiddenGiftRecord dynamicRec{
		.id = id,
		.stars = 50,
		.title = QString("Gift #%1").arg(id),
		.emoji = u"🎁"_q,
	};
	return MakeHiddenStarGiftFromRecord(session, dynamicRec);
}

} // namespace Data
