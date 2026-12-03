// This file is part of Whitegram for Desktop.
#pragma once

namespace Ui {
class InputField;
} // namespace Ui

// "Autocorrect": fixes typos with the spellchecker and adds punctuation.
namespace WhiteFeatures::Autocorrect {

void Attach(not_null<Ui::InputField*> field);

// Adds the final period to a message right before it is sent.
void FinishMessage(not_null<Ui::InputField*> field);

struct TextEdit {
	int from = 0;
	int till = 0;
	QString with;
};

// The closest suggestion within a typo distance, or an empty string.
[[nodiscard]] QString PickCorrection(
	const QString &word,
	const std::vector<QString> &suggestions);

// Edit for the text of a line that ends with the just typed character.
[[nodiscard]] std::optional<TextEdit> PunctuationEdit(
	const QString &text,
	bool commas,
	bool capitalize);

[[nodiscard]] std::optional<TextEdit> FinalDotEdit(const QString &text);

} // namespace WhiteFeatures::Autocorrect
