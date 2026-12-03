// This file is part of Whitegram for Desktop.
#pragma once

namespace Ui {
class InputField;
} // namespace Ui

// "Format pasted code as a block": pasted code becomes a pre block.
namespace WhiteFeatures::CodePaste {

void Attach(not_null<Ui::InputField*> field);

} // namespace WhiteFeatures::CodePaste
