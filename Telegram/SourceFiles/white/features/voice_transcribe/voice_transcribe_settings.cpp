// This file is part of Whitegram for Desktop.
#include "white/features/voice_transcribe/voice_transcribe_settings.h"

#include "lang/lang_instance.h"
#include "settings/settings_builder.h"
#include "white/features/voice_transcribe/voice_transcribe.h"
#include "white/ui/settings/settings_main.h"
#include "white/ui/settings/white_builder.h"
#include "white/white_settings.h"
#include "styles/style_settings.h"

namespace WhiteFeatures::VoiceTranscribe {
namespace {

constexpr auto kLimits = std::array{ 30, 60, 120, 300 };
constexpr auto kLanguages = std::array{ "auto", "ru", "en" };

[[nodiscard]] rpl::producer<QString> Tr(const char *ru, const char *en) {
	return Settings::trWhitegram(QString::fromUtf8(ru), QString(en));
}

[[nodiscard]] QString TrNow(const char *ru, const char *en) {
	const auto &lang = Lang::GetInstance();
	const auto isRu = lang.id().startsWith(u"ru"_q)
		|| lang.baseId().startsWith(u"ru"_q);
	return QString::fromUtf8(isRu ? ru : en);
}

[[nodiscard]] int LimitIndex() {
	const auto &settings = WhiteSettings::getInstance();
	const auto limit = settings.voiceTranscribeAutoLimit();
	const auto i = ranges::find(kLimits, limit);
	return (i != end(kLimits)) ? int(i - begin(kLimits)) : 1;
}

[[nodiscard]] int LanguageIndex() {
	const auto &settings = WhiteSettings::getInstance();
	const auto value = settings.voiceTranscribeLanguage().toStdString();
	const auto i = ranges::find(kLanguages, value);
	return (i != end(kLanguages)) ? int(i - begin(kLanguages)) : 0;
}

[[nodiscard]] rpl::producer<QString> ModelLabel() {
	return rpl::combine(
		ModelStateValue(),
		DownloadPercentValue()
	) | rpl::map([](ModelState state, int percent) {
		switch (state) {
		case ModelState::Ready: return TrNow("Скачана", "Downloaded");
		case ModelState::Downloading:
			return TrNow("Отменить", "Cancel")
				+ u" · %1%"_q.arg(percent);
		case ModelState::Failed:
			return TrNow("Ошибка, повторить", "Failed, retry");
		case ModelState::Missing: break;
		}
		return TrNow("Скачать · 33 МБ", "Download · 33 MB");
	});
}

} // namespace

void BuildSettings(Settings::Builder::SectionBuilder &builder) {
	if (!Available()) {
		return;
	}
	auto white = Settings::WhiteBuilder::WhiteSectionBuilder(builder);
	const auto settings = &WhiteSettings::getInstance();
	RefreshModelState();

	builder.addSubsectionTitle(Tr(
		"Расшифровка голосовых",
		"Voice message transcription"));
	white.addChooseButton({
		.id = u"whitegram/voiceTranscribeLocal"_q,
		.title = Tr("Распознавать", "Recognize"),
		.boxTitle = Tr("Где распознавать", "Where to recognize"),
		.initialSelection = settings->voiceTranscribeLocal() ? 0 : 1,
		.options = {
			TrNow("На этом компьютере", "On this computer"),
			TrNow("Через Telegram", "With Telegram"),
		},
		.setter = [=](int index) {
			settings->setVoiceTranscribeLocal(index == 0);
		},
		.keywords = {
			u"voice"_q,
			u"transcribe"_q,
			u"speech"_q,
			QString::fromUtf8("голосовые"),
			QString::fromUtf8("расшифровка"),
			QString::fromUtf8("кружки"),
		},
	});
	builder.scope([&] {
		white.addSettingToggle({
			.id = u"whitegram/voiceTranscribeAuto"_q,
			.title = Tr(
				"Расшифровывать автоматически",
				"Transcribe automatically"),
			.getter = &WhiteSettings::voiceTranscribeAuto,
			.setter = &WhiteSettings::setVoiceTranscribeAuto,
		});
		white.addChooseButton({
			.id = u"whitegram/voiceTranscribeAutoLimit"_q,
			.title = Tr("Если не длиннее", "If not longer than"),
			.boxTitle = Tr("Длительность", "Duration"),
			.initialSelection = LimitIndex(),
			.options = {
				TrNow("30 секунд", "30 seconds"),
				TrNow("1 минуты", "1 minute"),
				TrNow("2 минут", "2 minutes"),
				TrNow("5 минут", "5 minutes"),
			},
			.setter = [=](int i) {
				const auto limit = kLimits[i];
				settings->setVoiceTranscribeAutoLimit(limit);
			},
			.shown = settings->voiceTranscribeAutoValue(),
		});
		white.addChooseButton({
			.id = u"whitegram/voiceTranscribeLanguage"_q,
			.title = Tr("Язык речи", "Speech language"),
			.boxTitle = Tr("Язык речи", "Speech language"),
			.initialSelection = LanguageIndex(),
			.options = {
				TrNow("Определять сам", "Detect"),
				QString::fromUtf8("Русский"),
				u"English"_q,
			},
			.setter = [=](int i) {
				const auto id = kLanguages[i];
				settings->setVoiceTranscribeLanguage(
					QString::fromLatin1(id));
			},
		});
		builder.addButton({
			.id = u"whitegram/voiceTranscribeModel"_q,
			.title = Tr("Модель речи", "Speech model"),
			.st = &st::settingsButtonNoIcon,
			.label = ModelLabel(),
			.onClick = ToggleModelDownload,
		});
		const auto session = builder.session();
		const auto count = std::make_shared<rpl::variable<int>>(
			CachedCount(session));
		builder.addButton({
			.id = u"whitegram/voiceTranscribeClear"_q,
			.title = Tr(
				"Очистить расшифровки",
				"Clear transcripts"),
			.st = &st::settingsButtonNoIcon,
			.label = count->value() | rpl::map([](int value) {
				return value
					? QString::number(value)
					: QString();
			}),
			.onClick = [=] {
				ClearCache(session);
				*count = 0;
			},
		});
	}, settings->voiceTranscribeLocalValue());
	builder.addSkip();
	builder.addDividerText(Tr(
		"Кнопка расшифровки на голосовом или кружке показывает текст "
		"без Premium. Речь распознаётся на вашем компьютере: звук и "
		"текст никуда не отправляются, расшифровки хранятся в "
		"зашифрованных данных аккаунта. Модель (33 МБ) скачивается "
		"с GitHub один раз, по первому нажатию; автоматическая "
		"расшифровка ждёт, пока модель скачана. Если язык "
		"определяется неверно, выберите его вручную.",
		"The transcribe button on a voice or video message shows "
		"its text without Premium. Speech is recognized on your "
		"computer: the audio and the text are not sent anywhere, "
		"and transcripts are kept in the encrypted account data. "
		"The model (33 MB) is downloaded once from GitHub, on the "
		"first click; automatic transcription waits for it. If the "
		"language is detected wrong, choose it by hand."));
	builder.addSkip();
}

} // namespace WhiteFeatures::VoiceTranscribe
