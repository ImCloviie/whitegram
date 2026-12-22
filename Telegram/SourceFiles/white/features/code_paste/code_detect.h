// This file is part of Whitegram for Desktop.
#pragma once

#include <QtCore/QString>
#include <QtCore/QStringList>

// Pure checks behind "format pasted code as a block", Qt Core only.
namespace WhiteFeatures::CodePaste {

// Two or more lines where at least half look like source code.
[[nodiscard]] bool LooksLikeCode(const QString &text);

// Code block language id for the highlighter, empty when unsure.
[[nodiscard]] QString DetectLanguage(const QString &text);

// Names of the failed self-test cases, empty when everything passes.
[[nodiscard]] QStringList SelfTestFailures();

} // namespace WhiteFeatures::CodePaste
