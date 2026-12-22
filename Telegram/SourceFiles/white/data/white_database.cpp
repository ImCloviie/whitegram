// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "white/data/white_database.h"

// sqlite_orm converts strings with <codecvt>, deprecated since C++17.
#pragma warning(disable: 4996)

#include "white/data/entities.h"
#include "white/libs/sqlite/sqlite_orm.h"
#include "base/call_delayed.h"
#include "base/openssl_help.h"
#include "base/random.h"
#include "base/unixtime.h"
#include "core/application.h"

#include <openssl/evp.h>

using namespace sqlite_orm;
auto storage = make_storage(
	"./tdata/ayudata.db",
	make_table<SchemaVersion>(
		"SchemaVersion",
		make_column("id", &SchemaVersion::id, primary_key()),
		make_column("version", &SchemaVersion::version)
	),
	make_index("idx_deleted_message_userId_dialogId_topicId_messageId",
			   column<DeletedMessage>(&DeletedMessage::userId),
			   column<DeletedMessage>(&DeletedMessage::dialogId),
			   column<DeletedMessage>(&DeletedMessage::topicId),
			   column<DeletedMessage>(&DeletedMessage::messageId)),
	make_index("idx_edited_message_userId_dialogId_messageId",
			   column<EditedMessage>(&EditedMessage::userId),
			   column<EditedMessage>(&EditedMessage::dialogId),
			   column<EditedMessage>(&EditedMessage::messageId)),
	make_table<DeletedMessage>(
		"DeletedMessage",
		make_column("fakeId", &DeletedMessage::fakeId, primary_key().autoincrement()),
		make_column("userId", &DeletedMessage::userId),
		make_column("dialogId", &DeletedMessage::dialogId),
		make_column("groupedId", &DeletedMessage::groupedId),
		make_column("peerId", &DeletedMessage::peerId),
		make_column("fromId", &DeletedMessage::fromId),
		make_column("topicId", &DeletedMessage::topicId),
		make_column("messageId", &DeletedMessage::messageId),
		make_column("date", &DeletedMessage::date),
		make_column("flags", &DeletedMessage::flags),
		make_column("editDate", &DeletedMessage::editDate),
		make_column("views", &DeletedMessage::views),
		make_column("fwdFlags", &DeletedMessage::fwdFlags),
		make_column("fwdFromId", &DeletedMessage::fwdFromId),
		make_column("fwdName", &DeletedMessage::fwdName),
		make_column("fwdDate", &DeletedMessage::fwdDate),
		make_column("fwdPostAuthor", &DeletedMessage::fwdPostAuthor),
		make_column("replyFlags", &DeletedMessage::replyFlags),
		make_column("replyMessageId", &DeletedMessage::replyMessageId),
		make_column("replyPeerId", &DeletedMessage::replyPeerId),
		make_column("replyTopId", &DeletedMessage::replyTopId),
		make_column("replyForumTopic", &DeletedMessage::replyForumTopic),
		make_column("replySerialized", &DeletedMessage::replySerialized),
		make_column("entityCreateDate", &DeletedMessage::entityCreateDate),
		make_column("text", &DeletedMessage::text),
		make_column("textEntities", &DeletedMessage::textEntities),
		make_column("mediaPath", &DeletedMessage::mediaPath),
		make_column("hqThumbPath", &DeletedMessage::hqThumbPath),
		make_column("documentType", &DeletedMessage::documentType),
		make_column("documentSerialized", &DeletedMessage::documentSerialized),
		make_column("thumbsSerialized", &DeletedMessage::thumbsSerialized),
		make_column("documentAttributesSerialized", &DeletedMessage::documentAttributesSerialized),
		make_column("mimeType", &DeletedMessage::mimeType)
	),
	make_table<EditedMessage>(
		"EditedMessage",
		make_column("fakeId", &EditedMessage::fakeId, primary_key().autoincrement()),
		make_column("userId", &EditedMessage::userId),
		make_column("dialogId", &EditedMessage::dialogId),
		make_column("groupedId", &EditedMessage::groupedId),
		make_column("peerId", &EditedMessage::peerId),
		make_column("fromId", &EditedMessage::fromId),
		make_column("topicId", &EditedMessage::topicId),
		make_column("messageId", &EditedMessage::messageId),
		make_column("date", &EditedMessage::date),
		make_column("flags", &EditedMessage::flags),
		make_column("editDate", &EditedMessage::editDate),
		make_column("views", &EditedMessage::views),
		make_column("fwdFlags", &EditedMessage::fwdFlags),
		make_column("fwdFromId", &EditedMessage::fwdFromId),
		make_column("fwdName", &EditedMessage::fwdName),
		make_column("fwdDate", &EditedMessage::fwdDate),
		make_column("fwdPostAuthor", &EditedMessage::fwdPostAuthor),
		make_column("replyFlags", &EditedMessage::replyFlags),
		make_column("replyMessageId", &EditedMessage::replyMessageId),
		make_column("replyPeerId", &EditedMessage::replyPeerId),
		make_column("replyTopId", &EditedMessage::replyTopId),
		make_column("replyForumTopic", &EditedMessage::replyForumTopic),
		make_column("replySerialized", &EditedMessage::replySerialized),
		make_column("entityCreateDate", &EditedMessage::entityCreateDate),
		make_column("text", &EditedMessage::text),
		make_column("textEntities", &EditedMessage::textEntities),
		make_column("mediaPath", &EditedMessage::mediaPath),
		make_column("hqThumbPath", &EditedMessage::hqThumbPath),
		make_column("documentType", &EditedMessage::documentType),
		make_column("documentSerialized", &EditedMessage::documentSerialized),
		make_column("thumbsSerialized", &EditedMessage::thumbsSerialized),
		make_column("documentAttributesSerialized", &EditedMessage::documentAttributesSerialized),
		make_column("mimeType", &EditedMessage::mimeType)
	),
	make_table<DeletedDialog>(
		"DeletedDialog",
		make_column("fakeId", &DeletedDialog::fakeId, primary_key().autoincrement()),
		make_column("userId", &DeletedDialog::userId),
		make_column("dialogId", &DeletedDialog::dialogId),
		make_column("peerId", &DeletedDialog::peerId),
		make_column("folderId", &DeletedDialog::folderId),
		make_column("topMessage", &DeletedDialog::topMessage),
		make_column("lastMessageDate", &DeletedDialog::lastMessageDate),
		make_column("flags", &DeletedDialog::flags),
		make_column("entityCreateDate", &DeletedDialog::entityCreateDate)
	),
	make_table<RegexFilter>(
		"RegexFilter",
		make_column("id", &RegexFilter::id, primary_key()),
		make_column("text", &RegexFilter::text),
		make_column("enabled", &RegexFilter::enabled),
		make_column("reversed", &RegexFilter::reversed),
		make_column("caseInsensitive", &RegexFilter::caseInsensitive),
		make_column("dialogId", &RegexFilter::dialogId)
	),
	make_table<RegexFilterGlobalExclusion>(
		"RegexFilterGlobalExclusion",
		make_column("fakeId", &RegexFilterGlobalExclusion::fakeId, primary_key().autoincrement()),
		make_column("dialogId", &RegexFilterGlobalExclusion::dialogId),
		make_column("filterId", &RegexFilterGlobalExclusion::filterId)
	),
	make_table<SpyMessageRead>(
		"SpyMessageRead",
		make_column("fakeId", &SpyMessageRead::fakeId, primary_key().autoincrement()),
		make_column("userId", &SpyMessageRead::userId),
		make_column("dialogId", &SpyMessageRead::dialogId),
		make_column("messageId", &SpyMessageRead::messageId),
		make_column("entityCreateDate", &SpyMessageRead::entityCreateDate)
	),
	make_table<SpyMessageContentsRead>(
		"SpyMessageContentsRead",
		make_column("fakeId", &SpyMessageContentsRead::fakeId, primary_key().autoincrement()),
		make_column("userId", &SpyMessageContentsRead::userId),
		make_column("dialogId", &SpyMessageContentsRead::dialogId),
		make_column("messageId", &SpyMessageContentsRead::messageId),
		make_column("entityCreateDate", &SpyMessageContentsRead::entityCreateDate)
	),
	make_index("idx_cached_user_userId", column<CachedUser>(&CachedUser::userId)),
	make_table<CachedUser>(
		"CachedUser",
		make_column("fakeId", &CachedUser::fakeId, primary_key().autoincrement()),
		make_column("userId", &CachedUser::userId),
		make_column("firstName", &CachedUser::firstName),
		make_column("lastName", &CachedUser::lastName),
		make_column("phone", &CachedUser::phone),
		make_column("username", &CachedUser::username),
		make_column("avatarPng", &CachedUser::avatarPng)
	)
);

namespace WhiteMigrations {

void migrateToV1(decltype(storage) &storage) {
	// drop RegexFilter table as we've added primary_key()
	try {
		storage.drop_table_if_exists("RegexFilter");
		LOG(("Migration to V1 successful."));
	} catch (const std::exception &ex) {
		LOG(("Migration to V1 failed: %1").arg(ex.what()));
	}
}

}

void runMigrations(decltype(storage) &storage) {
	constexpr int kLatestVersion = 1;

	const std::map<int, Fn<void(decltype(storage) &)>> migrations = {
		{1, WhiteMigrations::migrateToV1},
	};

	int currentVersion = 0;
	try {
		if (auto versionRow = storage.get_pointer<SchemaVersion>(1)) {
			currentVersion = versionRow->version;
		} else {
			storage.insert(SchemaVersion{1, 0});
		}
	} catch (...) {
		LOG(("No SchemaVersion, assuming 0"));
		storage.insert(SchemaVersion{1, 0});
	}

	if (currentVersion >= kLatestVersion) {
		LOG(("Database is ok"));
		return;
	}

	LOG(("Database version: %1. Latest version: %2.").arg(currentVersion).arg(kLatestVersion));

	for (int v = currentVersion + 1; v <= kLatestVersion; ++v) {
		if (migrations.contains(v)) {
			try {
				LOG(("Migration for version: %1").arg(v));
				storage.begin_transaction();

				migrations.at(v)(storage);

				storage.update_all(set(c(&SchemaVersion::version) = v), where(c(&SchemaVersion::id) == 1));
				storage.commit();
				LOG(("Applied migration for version: %1.").arg(v));
			} catch (...) {
				storage.rollback();
				LOG(("Failed to apply migration for version: %1.").arg(v));
				WhiteDatabase::moveCurrentDatabase();

				return;
			}
		}
	}
}

namespace WhiteDatabase {
namespace {

// Text of the saved messages is sealed with AES-256-GCM under a key made
// from the local key of the profile, so it is as protected as the cache.
constexpr auto kSealPrefix = "wgenc1:";
constexpr auto kNonceSize = 12;
constexpr auto kTagSize = 16;
constexpr auto kSealBatch = 100;
constexpr auto kSealDelay = crl::time(30);
// The database is free for the interface most of the time.
constexpr auto kSealRestFactor = 4;
// WHY: sealing writes from its own connection. A slow disk may hold the
// lock for seconds, and a message that gives up waiting would be lost.
constexpr auto kBusyTimeout = 15000;

QByteArray SealKey;

[[nodiscard]] QByteArray SealBytes(
		const QByteArray &plain,
		const QByteArray &key) {
	Expects(!key.isEmpty());

	auto nonce = QByteArray(kNonceSize, Qt::Uninitialized);
	base::RandomFill(nonce.data(), nonce.size());
	auto encrypted = QByteArray(plain.size(), Qt::Uninitialized);
	auto tag = QByteArray(kTagSize, Qt::Uninitialized);
	const auto context = EVP_CIPHER_CTX_new();
	const auto guard = gsl::finally([&] { EVP_CIPHER_CTX_free(context); });
	const auto bytes = [](QByteArray &array) {
		return reinterpret_cast<uchar*>(array.data());
	};
	auto length = 0;
	if (!context
		|| EVP_EncryptInit_ex(
			context,
			EVP_aes_256_gcm(),
			nullptr,
			reinterpret_cast<const uchar*>(key.constData()),
			bytes(nonce)) != 1
		|| EVP_EncryptUpdate(
			context,
			bytes(encrypted),
			&length,
			reinterpret_cast<const uchar*>(plain.constData()),
			plain.size()) != 1
		|| EVP_EncryptFinal_ex(context, bytes(encrypted) + length, &length) != 1
		|| EVP_CIPHER_CTX_ctrl(
			context,
			EVP_CTRL_GCM_GET_TAG,
			kTagSize,
			tag.data()) != 1) {
		throw std::runtime_error("could not seal the message text");
	}
	return kSealPrefix + (nonce + tag + encrypted).toBase64();
}

[[nodiscard]] std::optional<QByteArray> OpenBytes(const QByteArray &sealed) {
	auto data = QByteArray::fromBase64(sealed.mid(int(strlen(kSealPrefix))));
	if (SealKey.isEmpty() || data.size() < kNonceSize + kTagSize) {
		return std::nullopt;
	}
	auto nonce = data.left(kNonceSize);
	auto tag = data.mid(kNonceSize, kTagSize);
	const auto encrypted = data.mid(kNonceSize + kTagSize);
	auto plain = QByteArray(encrypted.size(), Qt::Uninitialized);
	const auto context = EVP_CIPHER_CTX_new();
	const auto guard = gsl::finally([&] { EVP_CIPHER_CTX_free(context); });
	auto length = 0;
	if (!context
		|| EVP_DecryptInit_ex(
			context,
			EVP_aes_256_gcm(),
			nullptr,
			reinterpret_cast<const uchar*>(SealKey.constData()),
			reinterpret_cast<const uchar*>(nonce.constData())) != 1
		|| EVP_DecryptUpdate(
			context,
			reinterpret_cast<uchar*>(plain.data()),
			&length,
			reinterpret_cast<const uchar*>(encrypted.constData()),
			encrypted.size()) != 1
		|| EVP_CIPHER_CTX_ctrl(
			context,
			EVP_CTRL_GCM_SET_TAG,
			kTagSize,
			tag.data()) != 1
		|| EVP_DecryptFinal_ex(
			context,
			reinterpret_cast<uchar*>(plain.data()) + length,
			&length) != 1) {
		return std::nullopt;
	}
	return plain;
}

template <typename Container>
[[nodiscard]] QByteArray ToBytes(const Container &value) {
	return QByteArray(value.data(), int(value.size()));
}

template <typename Container>
void Seal(Container &value, const QByteArray &key) {
	const auto sealed = SealBytes(ToBytes(value), key);
	value = Container(sealed.begin(), sealed.end());
}

// Rows written before sealing are returned as they are.
template <typename Container>
[[nodiscard]] bool Open(Container &value) {
	const auto bytes = ToBytes(value);
	if (!bytes.startsWith(kSealPrefix)) {
		return true;
	}
	const auto opened = OpenBytes(bytes);
	if (!opened) {
		return false;
	}
	value = Container(opened->begin(), opened->end());
	return true;
}

template <typename Message>
[[nodiscard]] Message Sealed(const Message &message) {
	auto result = message;
	Seal(result.text, SealKey);
	Seal(result.textEntities, SealKey);
	return result;
}

// Rows of a profile that was reset can't be opened anymore, they are skipped.
template <typename Message>
[[nodiscard]] std::vector<Message> Opened(std::vector<Message> list) {
	list.erase(ranges::remove_if(list, [](Message &message) {
		return !Open(message.text) || !Open(message.textEntities);
	}), end(list));
	return list;
}

template <typename Message>
[[nodiscard]] bool SealOldBatch(
		decltype(storage) &db,
		const QByteArray &key) {
	// The last checked row, kept as a "schema version" of this table. Rows
	// are numbered in order, so a finished one is never read again.
	constexpr auto kProgressId = std::is_same_v<Message, DeletedMessage>
		? 2
		: 3;
	const auto progress = db.get_pointer<SchemaVersion>(kProgressId);
	const auto after = ID(progress ? progress->version : 0);
	const auto rows = db.select(
		columns(
			column<Message>(&Message::fakeId),
			column<Message>(&Message::text),
			column<Message>(&Message::textEntities)),
		where(column<Message>(&Message::fakeId) > after),
		order_by(column<Message>(&Message::fakeId)),
		limit(kSealBatch));
	if (rows.empty()) {
		return false;
	}
	db.begin_transaction();
	for (auto [id, text, entities] : rows) {
		if (ToBytes(text).startsWith(kSealPrefix)) {
			continue;
		}
		Seal(text, key);
		Seal(entities, key);
		db.update_all(
			set(
				assign(column<Message>(&Message::text), text),
				assign(column<Message>(&Message::textEntities), entities)),
			where(column<Message>(&Message::fakeId) == id));
	}
	db.replace(SchemaVersion{ kProgressId, int(std::get<0>(rows.back())) });
	db.commit();
	return true;
}

// WHY: a database of several gigabytes takes many minutes of disk writes, so
// they go through a connection of their own and never on the main thread.
void SealOldRows(
		std::shared_ptr<decltype(storage)> db,
		const QByteArray &key) {
	crl::async([=] {
		const auto started = crl::now();
		auto more = false;
		try {
			const auto deleted = SealOldBatch<DeletedMessage>(*db, key);
			const auto edited = SealOldBatch<EditedMessage>(*db, key);
			more = deleted || edited;
		} catch (std::exception &ex) {
			try {
				db->rollback();
			} catch (...) {
			}
			LOG(("Failed to seal saved messages: %1").arg(ex.what()));
		}
		if (!more) {
			return;
		}
		const auto rest = kSealRestFactor * (crl::now() - started);
		crl::on_main([=] {
			if (Core::IsAppLaunched()) {
				base::call_delayed(
					std::max(kSealDelay, rest),
					&Core::App(),
					[=] { SealOldRows(db, key); });
			}
		});
	});
}

} // namespace

void unlock(const QByteArray &key) {
	SealKey = key;
	SealOldRows(std::make_shared<decltype(storage)>(storage), key);
}

void moveCurrentDatabase() {
	const auto time = base::unixtime::now();

	if (QFile::exists("./tdata/ayudata.db")) {
		QFile::rename("./tdata/ayudata.db", QString("./tdata/ayudata_%1.db").arg(time));
	}

	if (QFile::exists("./tdata/ayudata.db-shm")) {
		QFile::rename("./tdata/ayudata.db-shm", QString("./tdata/ayudata_%1.db-shm").arg(time));
	}

	if (QFile::exists("./tdata/ayudata.db-wal")) {
		QFile::rename("./tdata/ayudata.db-wal", QString("./tdata/ayudata_%1.db-wal").arg(time));
	}
}

void initialize() {
	// The text that was there before sealing must not stay in free pages.
	storage.on_open = [](sqlite3 *db) {
		sqlite3_exec(db, "PRAGMA secure_delete = ON", nullptr, nullptr, nullptr);
		sqlite3_busy_timeout(db, kBusyTimeout);
	};
	try {
		storage.sync_schema(true);

		runMigrations(storage);

		storage.sync_schema(true);
	} catch (const std::exception &ex) {
		LOG(("Database initialization failed: %1").arg(ex.what()));
		moveCurrentDatabase();

		storage.sync_schema(true);
		if (!storage.get_pointer<SchemaVersion>(1)) {
			storage.insert(SchemaVersion{1, 0});
		}
	}
}

void addEditedMessage(const EditedMessage &message) {
	try {
		storage.begin_transaction();
		storage.insert(Sealed(message));
		storage.commit();
	} catch (std::exception &ex) {
		try {
			storage.rollback();
		} catch (...) {
		}
		LOG(("Failed to save edited message for some reason: %1").arg(ex.what()));
	}
}

std::vector<EditedMessage> getEditedMessages(ID userId, ID dialogId, ID messageId, ID minId, ID maxId, int totalLimit) {
	try {
		return Opened(storage.get_all<EditedMessage>(
			where(
				column<EditedMessage>(&EditedMessage::userId) == userId and
				column<EditedMessage>(&EditedMessage::dialogId) == dialogId and
				column<EditedMessage>(&EditedMessage::messageId) == messageId and
				(column<EditedMessage>(&EditedMessage::fakeId) > minId or minId == 0) and
				(column<EditedMessage>(&EditedMessage::fakeId) < maxId or maxId == 0)
			),
			order_by(column<EditedMessage>(&EditedMessage::fakeId)).desc(),
			limit(totalLimit)
		));
	} catch (std::exception &ex) {
		LOG(("Failed to get edited messages: %1").arg(ex.what()));
		return {};
	}
}

bool hasRevisions(ID userId, ID dialogId, ID messageId) {
	try {
		return !storage.select(
			columns(column<EditedMessage>(&EditedMessage::messageId)),
			where(
				column<EditedMessage>(&EditedMessage::userId) == userId and
				column<EditedMessage>(&EditedMessage::dialogId) == dialogId and
				column<EditedMessage>(&EditedMessage::messageId) == messageId
			),
			limit(1)
		).empty();
	} catch (std::exception &ex) {
		LOG(("Failed to check if message has revisions: %1").arg(ex.what()));
		return false;
	}
}

void addDeletedMessage(const DeletedMessage &message) {
	try {
		storage.begin_transaction();
		storage.insert(Sealed(message));
		storage.commit();
	} catch (std::exception &ex) {
		try {
			storage.rollback();
		} catch (...) {
		}
		LOG(("Failed to save edited message for some reason: %1").arg(ex.what()));
	}
}

std::vector<DeletedMessage> getDeletedMessages(ID userId, ID dialogId, ID topicId, ID minId, ID maxId, int totalLimit, const std::string &searchQuery) {
	try {
		const auto condition = where(
			column<DeletedMessage>(&DeletedMessage::userId) == userId and
			column<DeletedMessage>(&DeletedMessage::dialogId) == dialogId and
			(column<DeletedMessage>(&DeletedMessage::topicId) == topicId or topicId == 0) and
			(column<DeletedMessage>(&DeletedMessage::messageId) > minId or minId == 0) and
			(column<DeletedMessage>(&DeletedMessage::messageId) < maxId or maxId == 0)
		);
		const auto order = order_by(
			column<DeletedMessage>(&DeletedMessage::messageId)).desc();
		if (searchQuery.empty()) {
			return Opened(storage.get_all<DeletedMessage>(
				condition,
				order,
				limit(totalLimit)));
		}

		// The text is sealed, so the database can't search in it.
		const auto query = QString::fromStdString(searchQuery);
		auto result = Opened(storage.get_all<DeletedMessage>(condition, order));
		result.erase(ranges::remove_if(result, [&](const DeletedMessage &message) {
			return !QString::fromStdString(message.text).contains(
				query,
				Qt::CaseInsensitive);
		}), end(result));
		if (int(result.size()) > totalLimit) {
			result.resize(totalLimit);
		}
		return result;
	} catch (std::exception &ex) {
		LOG(("Failed to get deleted messages: %1").arg(ex.what()));
		return {};
	}
}

bool hasDeletedMessages(ID userId, ID dialogId, ID topicId) {
	try {
		return !storage.select(
			columns(column<DeletedMessage>(&DeletedMessage::dialogId)),
			where(
				column<DeletedMessage>(&DeletedMessage::userId) == userId and
				column<DeletedMessage>(&DeletedMessage::dialogId) == dialogId and
				(column<DeletedMessage>(&DeletedMessage::topicId) == topicId or topicId == 0)
			),
			limit(1)
		).empty();
	} catch (std::exception &ex) {
		LOG(("Failed to check if dialog has deleted message: %1").arg(ex.what()));
		return false;
	}
}

void removeDeletedMessage(ID userId, ID dialogId, ID messageId) {
	try {
		storage.remove_all<DeletedMessage>(
			where(
				column<DeletedMessage>(&DeletedMessage::userId) == userId and
				column<DeletedMessage>(&DeletedMessage::dialogId) == dialogId and
				column<DeletedMessage>(&DeletedMessage::messageId) == messageId
			)
		);
	} catch (std::exception &ex) {
		LOG(("Failed to remove deleted message: %1").arg(ex.what()));
	}
}

void clearDeletedMessages(ID userId, ID dialogId, ID topicId) {
	try {
		storage.remove_all<DeletedMessage>(
			where(
				column<DeletedMessage>(&DeletedMessage::userId) == userId and
				column<DeletedMessage>(&DeletedMessage::dialogId) == dialogId and
				(column<DeletedMessage>(&DeletedMessage::topicId) == topicId or topicId == 0)
			)
		);
	} catch (std::exception &) {
	}
}

template<typename T>
std::vector<T> getAllT() {
	try {
		return storage.get_all<T>();
	} catch (std::exception &ex) {
		LOG(("Failed to get all: %1").arg(ex.what()));
		return {};
	}
}

std::vector<RegexFilter> getAllRegexFilters() {
	return getAllT<RegexFilter>();
}

std::vector<RegexFilterGlobalExclusion> getAllFiltersExclusions() {
	return getAllT<RegexFilterGlobalExclusion>();
}

std::vector<RegexFilter> getExcludedByDialogId(ID dialogId) {
	try {
		return storage.get_all<RegexFilter>(
			where(in(&RegexFilter::id,
					 storage.select(columns(&RegexFilterGlobalExclusion::filterId),
									where(is_equal(&RegexFilterGlobalExclusion::dialogId, dialogId))
					 )
			))
		);
	} catch (std::exception &ex) {
		LOG(("Failed to get excluded by dialog id: %1").arg(ex.what()));
		return {};
	}
}

int getCount() {
	try {
		return storage.count<RegexFilter>();
	} catch (std::exception &ex) {
		LOG(("Failed to get count: %1").arg(ex.what()));
		return 0;
	}
}

RegexFilter getById(std::vector<char> id) {
	try {
		return storage.get<RegexFilter>(
			where(column<RegexFilter>(&RegexFilter::id) == std::move(id))
		);
	} catch (std::exception &ex) {
		LOG(("Failed to get filters by id: %1").arg(ex.what()));
		return {};
	}
}

std::vector<RegexFilter> getShared() {
	try {
		return storage.get_all<RegexFilter>(
			where(is_null(column<RegexFilter>(&RegexFilter::dialogId)))
		);
	} catch (std::exception &ex) {
		LOG(("Failed to get shared filters: %1").arg(ex.what()));
		return {};
	}
}

std::vector<RegexFilter> getByDialogId(ID dialogId) {
	try {
		return storage.get_all<RegexFilter>(
			where(column<RegexFilter>(&RegexFilter::dialogId) == dialogId)
		);
	} catch (std::exception &ex) {
		LOG(("Failed to get filters by dialog id: %1").arg(ex.what()));
		return {};
	}
}

void addRegexFilter(const RegexFilter &filter) {
	try {
		storage.begin_transaction();
		storage.replace(filter); // we're using replace as we set std::vector<char> as primary key
		storage.commit();
	} catch (std::exception &ex) {
		try {
			storage.rollback();
		} catch (...) {
		}
		LOG(("Failed to save regex filter for some reason: %1").arg(ex.what()));
	}
}

void addRegexExclusion(const RegexFilterGlobalExclusion &exclusion) {
	try {
		storage.begin_transaction();
		storage.insert(exclusion);
		storage.commit();
	} catch (std::exception &ex) {
		try {
			storage.rollback();
		} catch (...) {
		}
		LOG(("Failed to save regex filter exclusion for some reason: %1").arg(ex.what()));
	}
}

void updateRegexFilter(const RegexFilter &filter) {
	try {
		storage.update_all(
			set(
				c(&RegexFilter::text) = filter.text,
				c(&RegexFilter::enabled) = filter.enabled,
				c(&RegexFilter::reversed) = filter.reversed,
				c(&RegexFilter::caseInsensitive) = filter.caseInsensitive,
				c(&RegexFilter::dialogId) = filter.dialogId
			),
			where(c(&RegexFilter::id) == filter.id)
		);
	} catch (std::exception &ex) {
		LOG(("Failed to update regex filter for some reason: %1").arg(ex.what()));
	}
}

void deleteFilter(const std::vector<char> &id) {
	try {
		storage.remove_all<RegexFilter>(
			where(column<RegexFilter>(&RegexFilter::id) == id)
		);
	} catch (std::exception &ex) {
		LOG(("Failed to delete regex filter for some reason: %1").arg(ex.what()));
	}
}

void deleteExclusionsByFilterId(const std::vector<char> &id) {
	try {
		storage.remove_all<RegexFilterGlobalExclusion>(
			where(column<RegexFilterGlobalExclusion>(&RegexFilterGlobalExclusion::filterId) == id)
		);
	} catch (std::exception &ex) {
		LOG(("Failed to delete regex filter exclusion by filter id for some reason: %1").arg(ex.what()));
	}
}

void deleteExclusion(ID dialogId, std::vector<char> filterId) {
	try {
		storage.remove_all<RegexFilterGlobalExclusion>(
			where(column<RegexFilterGlobalExclusion>(&RegexFilterGlobalExclusion::filterId) == filterId and
				column<RegexFilterGlobalExclusion>(&RegexFilterGlobalExclusion::dialogId) == dialogId
			)
		);
	} catch (std::exception &ex) {
		LOG(("Failed to delete regex filter exclusion for some reason: %1").arg(ex.what()));
	}
}

void deleteAllFilters() {
	try {
		storage.remove_all<RegexFilter>();
	} catch (std::exception &ex) {
		LOG(("Failed to delete all regex filter for some reason: %1").arg(ex.what()));
	}
}

void deleteAllExclusions() {
	try {
		storage.remove_all<RegexFilterGlobalExclusion>();
	} catch (std::exception &ex) {
		LOG(("Failed to delete all regex filter exclusions for some reason: %1").arg(ex.what()));
	}
}

bool hasFilters() {
	try {
		return !storage.select(
			columns(column<RegexFilter>(&RegexFilter::id)),
			limit(1)
		).empty();
	} catch (std::exception &ex) {
		LOG(("Failed to check if there's any filters: %1").arg(ex.what()));
		return false;
	}
}

bool hasPerDialogFilters() {
	try {
		return
			!storage.select(
				columns(column<RegexFilter>(&RegexFilter::id)),
				where(is_not_null(column<RegexFilter>(&RegexFilter::dialogId))),
				limit(1)
			).empty() ||
			!storage.select(
				columns(column<RegexFilterGlobalExclusion>(&RegexFilterGlobalExclusion::fakeId)),
				limit(1)
			).empty();
	} catch (std::exception &ex) {
		LOG(("Failed to check if there's any filters: %1").arg(ex.what()));
		return false;
	}
}

void updateCachedUser(const CachedUser &user) {
	try {
		storage.begin_transaction();
		auto existing = storage.get_all<CachedUser>(where(c(&CachedUser::userId) == user.userId));
		if (!existing.empty()) {
			auto existingUser = existing.front();
			existingUser.firstName = user.firstName;
			existingUser.lastName = user.lastName;
			existingUser.phone = user.phone;
			existingUser.username = user.username;
			if (!user.avatarPng.empty()) {
				existingUser.avatarPng = user.avatarPng;
			}
			storage.update(existingUser);
		} else {
			storage.insert(user);
		}
		storage.commit();
	} catch (...) {
		storage.rollback();
	}
}

std::optional<CachedUser> getCachedUser(ID userId) {
	try {
		auto existing = storage.get_all<CachedUser>(where(c(&CachedUser::userId) == userId), limit(1));
		if (!existing.empty()) {
			return existing.front();
		}
	} catch (...) {
	}
	return std::nullopt;
}

}
