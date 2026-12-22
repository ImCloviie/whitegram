// This file is part of Whitegram for Desktop.
#include "white/features/code_paste/code_paste.h"

#include "ui/text/text_entity.h"
#include "ui/widgets/fields/input_field.h"
#include "white/features/code_paste/code_detect.h"
#include "white/white_settings.h"

namespace WhiteFeatures::CodePaste {
namespace {

// Run with WHITEGRAM_CODE_PASTE_SELFTEST=1, results go to log.txt.
void RunSelfTest() {
	auto failures = SelfTestFailures();
	// Tabs inside code are sent as four spaces, outside as two.
	auto sent = TextWithEntities{
		u"a\tb\n\tx;"_q,
		{ EntityInText(EntityType::Pre, 4, 3, u"cpp"_q) },
	};
	TextUtilities::ApplyServerCleaning(sent);
	const auto &pre = sent.entities.front();
	if (sent.text != u"a  b\n    x;"_q
		|| pre.offset() != 5
		|| pre.length() != 6) {
		failures.push_back(u"tabs: "_q + sent.text);
	}
	for (const auto &failure : failures) {
		LOG(("Whitegram code paste self-test: FAIL %1").arg(failure));
	}
	LOG(("Whitegram code paste self-test: %1"
		).arg(failures.isEmpty() ? u"ALL OK"_q : u"FAILED"_q));
}

} // namespace

void Attach(not_null<Ui::InputField*> field) {
	static auto selfTested = false;
	if (!selfTested
		&& qEnvironmentVariableIsSet("WHITEGRAM_CODE_PASTE_SELFTEST")) {
		selfTested = true;
		crl::on_main(RunSelfTest);
	}
	field->setCodePasteHook([](const QString &text)
			-> std::optional<QString> {
		const auto &settings = WhiteSettings::getInstance();
		if (!settings.formatPastedCode() || !LooksLikeCode(text)) {
			return std::nullopt;
		}
		return settings.detectCodeLanguage()
			? DetectLanguage(text)
			: QString();
	});
}

} // namespace WhiteFeatures::CodePaste
