// This file is part of Whitegram for Desktop.
#include "white/features/code_paste/code_detect.h"

#include <QtCore/QJsonDocument>
#include <QtCore/QRegularExpression>

#include <vector>

namespace WhiteFeatures::CodePaste {
namespace {

// A long paste is judged by its start.
constexpr auto kMaxLines = 200;
constexpr auto kMinLanguageScore = 3;

struct Marker {
	QRegularExpression regex;
	int weight = 0;
};

struct Language {
	QString id;
	std::vector<Marker> markers;
};

[[nodiscard]] QRegularExpression Regex(
		const char *pattern,
		bool caseless = false) {
	auto options = QRegularExpression::PatternOptions(
		QRegularExpression::MultilineOption);
	if (caseless) {
		options |= QRegularExpression::CaseInsensitiveOption;
	}
	return QRegularExpression(QString::fromUtf8(pattern), options);
}

[[nodiscard]] QStringList Lines(const QString &text) {
	auto normalized = text;
	normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
	normalized.replace(QChar('\r'), QChar('\n'));
	auto result = normalized.split(QChar('\n'));
	if (result.size() > kMaxLines) {
		result.resize(kMaxLines);
	}
	return result;
}

// The line without string literals and trailing comments.
[[nodiscard]] QString Bare(const QString &line) {
	auto result = QString();
	auto quote = QChar();
	for (auto i = 0, size = int(line.size()); i != size; ++i) {
		const auto ch = line[i];
		if (!quote.isNull()) {
			if (ch == '\\') {
				++i;
			} else if (ch == quote) {
				quote = QChar();
			}
			continue;
		} else if (ch == '"' || ch == '\'' || ch == '`') {
			quote = ch;
			continue;
		} else if (ch == '#'
			|| (ch == '/' && i + 1 < size && line[i + 1] == '/')) {
			break;
		}
		result.append(ch);
	}
	return result;
}

[[nodiscard]] bool HasCyrillic(const QString &text) {
	for (const auto ch : text) {
		if (ch.unicode() >= 0x0400 && ch.unicode() <= 0x04FF) {
			return true;
		}
	}
	return false;
}

[[nodiscard]] bool IsCodeLine(const QString &line) {
	// Prose keywords count only with code punctuation after them.
	static const auto kKeyword = Regex(
		R"(^\s*(def|class|import|from|return|function|const|let|var|val|)"
		R"(fun|fn|func|package|using|namespace|struct|enum|public|private|)"
		R"(protected|static|void|int|bool|char|auto|if|for|while|switch|)"
		R"(case|else|elif|try|catch|except|with|export|interface|type|impl|)"
		R"(pub|use|select|insert|update|delete|create|where)\b)"
		R"([^\n]*[(){}\[\]=:;<>"'*])");
	static const auto kAlone = Regex(
		R"(^\s*(return|break|continue|pass|else|end|fi|done|then|do|)"
		R"(raise|yield)\s*;?\s*$)");
	static const auto kSql = Regex(
		R"(^\s*(SELECT|INSERT|UPDATE|DELETE|CREATE|ALTER|DROP|WHERE|FROM|)"
		R"(JOIN|LEFT JOIN|INNER JOIN|GROUP BY|ORDER BY|VALUES|SET)\b)");
	static const auto kShell = Regex(
		R"(^\s*(\$\s+)?(sudo|apt|apt-get|npm|npx|yarn|pip3?|git|cd|ls|)"
		R"(echo|export|curl|wget|chmod|mkdir|rm|cp|mv|docker|brew|cargo|)"
		R"(make|cmake|python3?|node)\s+\S)");
	static const auto kDirective = Regex(
		R"(^\s*(#include|#define|#pragma|#if|#ifdef|#ifndef|#endif|#!/|)"
		R"(//|/\*|\*/))");
	static const auto kStructure = Regex(
		R"([{}\[(]\s*$|^\s*[)\]}>]+[;,]?\s*$)");
	static const auto kSemicolon = Regex(R"(;\s*$)");
	static const auto kCodeChar = Regex(R"([(=\[\]"'<>])");
	static const auto kToken = Regex(
		R"(=>|::|===|!==|==|!=|&&|\|\||\+=|-=|:=|\w->\w|\+\+|\s--\w)");
	static const auto kCall = Regex(R"([A-Za-z_]\w*\()");
	static const auto kJsonKey = Regex(R"(^\s*"[^"]+"\s*:)");
	static const auto kTag = Regex(R"(</?[A-Za-z][\w-]*(\s[^<>]*)?/?>)");
	static const auto kCssProperty = Regex(
		R"(^\s*[a-z-]+\s*:\s*[^;:{}()]+;\s*$)");
	static const auto kAssign = Regex(R"(^\s*[A-Za-z_][\w.\[\]]*\s*=\s*\S)");

	if (HasCyrillic(Bare(line))) {
		return false;
	}
	const auto any = [&](const QRegularExpression &regex) {
		return regex.match(line).hasMatch();
	};
	return any(kKeyword)
		|| any(kAlone)
		|| any(kSql)
		|| any(kShell)
		|| any(kDirective)
		|| any(kStructure)
		|| (any(kSemicolon) && any(kCodeChar))
		|| any(kToken)
		|| any(kCall)
		|| any(kJsonKey)
		|| any(kTag)
		|| any(kCssProperty)
		|| any(kAssign);
}

[[nodiscard]] const std::vector<Language> &Languages() {
	static const auto result = std::vector<Language>{
		{ QStringLiteral("cpp"), {
			{ Regex(R"(^\s*#include\s*[<"])"), 5 },
			{ Regex(R"(\bstd::)"), 4 },
			{ Regex(R"(\w::\w)"), 2 },
			{ Regex(R"(\bnullptr\b)"), 3 },
			{ Regex(R"(\w->\w)"), 2 },
			{ Regex(R"(^\s*((static|inline|virtual|const)\s+)*)"
				R"((void|bool|int|auto|char|double|float|unsigned|size_t)\s+)"
				R"([\w:*&<>]+\s*\()"), 3 },
			{ Regex(R"(\bauto\s+[&*]?\w+\s*=)"), 2 },
			{ Regex(R"(\btemplate\s*<)"), 4 },
			{ Regex(R"(\b\w+<[\w:]+\*?>\s+\w)"), 2 },
			{ Regex(R"(^\s*#(pragma|define|ifdef|ifndef|endif)\b)"), 3 },
			{ Regex(R"(\bprintf\()"), 2 },
			{ Regex(R"(\bcout\s*<<)"), 4 },
		} },
		{ QStringLiteral("python"), {
			{ Regex(R"(^\s*def\s+\w+\s*\(.*\)\s*(->.*)?:\s*$)"), 5 },
			{ Regex(R"(^\s*(import\s+\w+|from\s+[\w.]+\s+import\b))"), 4 },
			{ Regex(R"(\bself\.)"), 3 },
			{ Regex(R"(^\s*(elif\b|except\b|finally:|try:|with\s.+:\s*$))"),
				3 },
			{ Regex(R"(^\s*(if|for|while)\s[^({;]*:\s*$)"), 2 },
			{ Regex(R"(\bprint\()"), 1 },
			{ Regex(R"(\b(None|True|False)\b)"), 1 },
			{ Regex(R"(__\w+__)"), 2 },
		} },
		{ QStringLiteral("javascript"), {
			{ Regex(R"(\bfunction\s*\w*\s*\()"), 3 },
			{ Regex(R"(=>)"), 2 },
			{ Regex(R"(\b(const|let|var)\s+\w+\s*=)"), 2 },
			{ Regex(R"(\bconsole\.\w+\()"), 4 },
			{ Regex(R"(\brequire\()"), 3 },
			{ Regex(R"(\b(document|window)\.\w)"), 2 },
			{ Regex(R"(===|!==)"), 3 },
			{ Regex(R"(^\s*import\s.+\sfrom\s+['"])"), 4 },
			{ Regex(R"(^\s*export\s+(default|const|function|class)\b)"), 3 },
			{ Regex(R"(\bundefined\b)"), 2 },
		} },
		{ QStringLiteral("typescript"), {
			{ Regex(R"(^\s*(export\s+)?(interface|type)\s+\w+)"), 3 },
			{ Regex(R"(:\s*(string|number|boolean|any|unknown|never)\b)"),
				4 },
			{ Regex(R"(\w\?:\s)"), 2 },
			{ Regex(R"(\bas\s+(string|number|const)\b)"), 2 },
			{ Regex(R"(^\s*(public|private|readonly)\s+\w+\s*:)"), 2 },
		} },
		{ QStringLiteral("java"), {
			{ Regex(R"(^\s*(public|private|protected)\s+(static\s+)?)"
				R"((final\s+)?[\w<>\[\]]+\s+\w+\s*\()"), 3 },
			{ Regex(R"(\bSystem\.out\.print)"), 5 },
			{ Regex(R"(^\s*import\s+java\.)"), 5 },
			{ Regex(R"(@Override\b)"), 4 },
			{ Regex(R"(^\s*package\s+[\w.]+;)"), 4 },
			{ Regex(R"(\bString\[\])"), 3 },
			{ Regex(R"(\bnew\s+[A-Z]\w*\s*[(<])"), 2 },
			{ Regex(R"(\bpublic\s+class\b)"), 2 },
		} },
		{ QStringLiteral("kotlin"), {
			{ Regex(R"(\bfun\s+(<[^>]+>\s*)?[\w.]+\s*\()"), 5 },
			{ Regex(R"(^\s*val\s+\w+)"), 3 },
			{ Regex(R"(\bprintln\()"), 2 },
			{ Regex(R"(\bdata\s+class\b)"), 4 },
			{ Regex(R"(\bcompanion\s+object\b)"), 4 },
			{ Regex(R"(^\s*import\s+(kotlin|kotlinx|android)\.)"), 5 },
			{ Regex(R"(\bwhen\s*\()"), 2 },
			{ Regex(R"(^\s*package\s+\w+\.[\w.]+\s*$)"), 3 },
		} },
		{ QStringLiteral("rust"), {
			{ Regex(R"(\bfn\s+\w+\s*[(<])"), 4 },
			{ Regex(R"(\blet\s+mut\b)"), 5 },
			{ Regex(R"(^\s*impl\b)"), 3 },
			{ Regex(R"(\bpub\s+(fn|struct|enum|mod|trait)\b)"), 4 },
			{ Regex(R"(^\s*use\s+\w+(::\w+)+)"), 4 },
			{ Regex(R"(\b\w+!\()"), 3 },
			{ Regex(R"(&(str|mut)\b)"), 3 },
			{ Regex(R"(\b(Vec|Option|Result|Box)<)"), 2 },
			{ Regex(R"(\bmatch\s+\w+.*\{)"), 2 },
		} },
		{ QStringLiteral("go"), {
			{ Regex(R"(^\s*package\s+\w+\s*$)"), 3 },
			{ Regex(R"(\bfunc\s+(\(\w+\s+\*?\w+\)\s*)?\w+\s*\()"), 5 },
			{ Regex(R"(:=)"), 3 },
			{ Regex(R"(\bfmt\.\w+)"), 4 },
			{ Regex(R"(^\s*import\s*\()"), 3 },
			{ Regex(R"(\berr\s*!=\s*nil\b)"), 5 },
			{ Regex(R"(\bgo\s+func\b)"), 3 },
			{ Regex(R"(\bchan\s+\w)"), 3 },
		} },
		{ QStringLiteral("csharp"), {
			{ Regex(R"(^\s*using\s+System\b)"), 5 },
			{ Regex(R"(\bConsole\.Write)"), 5 },
			{ Regex(R"(\{\s*get;)"), 4 },
			{ Regex(R"(\bpublic\s+(async\s+)?(Task|string)\b)"), 2 },
		} },
		{ QStringLiteral("bash"), {
			{ Regex(R"(^#!.*\b(ba|z)?sh\b)"), 6 },
			{ Regex(R"(^\s*(\$\s+)?(sudo|apt|apt-get|yum|npm|npx|yarn|pip3?|)"
				R"(git|cd|ls|echo|export|curl|wget|chmod|chown|mkdir|rm|cp|)"
				R"(mv|docker|brew|systemctl|cat|grep|tar|ssh|scp)\s)"), 3 },
			{ Regex(R"(^\s*(fi|done|esac)\s*$)"), 4 },
			{ Regex(R"(;\s*then\b|^\s*then\s*$)"), 4 },
			{ Regex(R"(\|\s*(grep|awk|sed|xargs|sort|head|tail)\b)"), 3 },
			{ Regex(R"(\$\{?\w+\}?)"), 1 },
			{ Regex(R"(\s--?[a-z][\w-]*)"), 1 },
		} },
		{ QStringLiteral("html"), {
			{ Regex(R"(<!DOCTYPE\s+html)", true), 6 },
			{ Regex(R"(</(html|head|body|div|span|p|a|ul|ol|li|script|)"
				R"(style|table|tr|td|button|form|section|header|footer|)"
				R"(nav|main|h[1-6])>)"), 4 },
			{ Regex(R"(<(div|span|a|p|img|input|br|meta|link)\b[^>]*>)"), 3 },
			{ Regex(R"(\b(class|href|src|id)=")"), 2 },
		} },
		{ QStringLiteral("css"), {
			{ Regex(R"(^\s*[a-z-]+\s*:\s*[^;:{}()]+;\s*$)"), 2 },
			{ Regex(R"(^\s*[.#][\w-]+[^(){};]*\{\s*$)"), 3 },
			{ Regex(R"(^\s*@(media|import|keyframes|font-face)\b)"), 4 },
			{ Regex(R"(\b\d+(px|em|rem|vh|vw)\b)"), 2 },
			{ Regex(R"(!important\b)"), 3 },
		} },
		{ QStringLiteral("sql"), {
			{ Regex(R"(\bSELECT\b[\s\S]+\bFROM\b)", true), 5 },
			{ Regex(R"(\b(INSERT\s+INTO|UPDATE\s+\w+\s+SET|DELETE\s+FROM|)"
				R"(CREATE\s+TABLE|ALTER\s+TABLE|DROP\s+TABLE)\b)", true), 5 },
			{ Regex(R"(\b(WHERE|GROUP BY|ORDER BY|LEFT JOIN|INNER JOIN)\b)"),
				2 },
		} },
	};
	return result;
}

} // namespace

bool LooksLikeCode(const QString &text) {
	auto lines = 0;
	auto code = 0;
	for (const auto &line : Lines(text)) {
		if (line.trimmed().isEmpty()) {
			continue;
		}
		++lines;
		if (IsCodeLine(line)) {
			++code;
		}
	}
	return (code >= 2) && (code * 2 >= lines);
}

QString DetectLanguage(const QString &text) {
	const auto trimmed = text.trimmed();
	if (trimmed.startsWith('{') || trimmed.startsWith('[')) {
		auto error = QJsonParseError();
		QJsonDocument::fromJson(trimmed.toUtf8(), &error);
		if (error.error == QJsonParseError::NoError) {
			return QStringLiteral("json");
		}
	}
	if (trimmed.startsWith(QStringLiteral("<?xml"))) {
		return QStringLiteral("xml");
	}
	const auto sample = Lines(text).join(QChar('\n'));
	const auto score = [&](const Language &language) {
		auto result = 0;
		for (const auto &marker : language.markers) {
			if (marker.regex.match(sample).hasMatch()) {
				result += marker.weight;
			}
		}
		return result;
	};
	auto best = QString();
	auto bestScore = kMinLanguageScore - 1;
	auto typescript = 0;
	for (const auto &language : Languages()) {
		const auto now = score(language);
		if (language.id == QStringLiteral("typescript")) {
			typescript = now;
		}
		if (now > bestScore) {
			best = language.id;
			bestScore = now;
		}
	}
	// TypeScript markers only add types on top of JavaScript.
	return (best == QStringLiteral("javascript") && typescript >= 3)
		? QStringLiteral("typescript")
		: best;
}

QStringList SelfTestFailures() {
	struct Case {
		const char *name;
		const char *text;
		bool code = false;
		const char *language = "";
	};
	const auto cases = std::vector<Case>{
		{ "cpp", "void SetBlurBehind(\n"
			"\tnot_null<QWidget*> window,\n"
			"\tbool enabled,\n"
			"\tQColor tint,\n"
			"\tint strength) {\n"
			"\tif (!window->internalWinId()) {\n"
			"\t\treturn;\n"
			"\t}\n", true, "cpp" },
		{ "cpp include", "#include <vector>\n\n"
			"int main() {\n"
			"    std::vector<int> v;\n"
			"    return 0;\n"
			"}\n", true, "cpp" },
		{ "python", "def greet(name):\n"
			"    if name:\n"
			"        print(f\"Hello, {name}\")\n"
			"    return None\n", true, "python" },
		{ "javascript", "const add = (a, b) => a + b;\n"
			"function hello() {\n"
			"  console.log(\"hi\");\n"
			"}\n", true, "javascript" },
		{ "typescript", "interface User {\n"
			"  name: string;\n"
			"  age?: number;\n"
			"}\n"
			"const greet = (user: User): string => `Hi ${user.name}`;\n",
			true, "typescript" },
		{ "json", "{\n"
			"  \"name\": \"whitegram\",\n"
			"  \"version\": 3,\n"
			"  \"beta\": true\n"
			"}\n", true, "json" },
		{ "java", "public class Main {\n"
			"    public static void main(String[] args) {\n"
			"        System.out.println(\"Hi\");\n"
			"    }\n"
			"}\n", true, "java" },
		{ "kotlin", "data class User(val name: String)\n\n"
			"fun main() {\n"
			"    val user = User(\"Ann\")\n"
			"    println(user.name)\n"
			"}\n", true, "kotlin" },
		{ "rust", "fn main() {\n"
			"    let mut total = 0;\n"
			"    for i in 0..10 {\n"
			"        total += i;\n"
			"    }\n"
			"    println!(\"{}\", total);\n"
			"}\n", true, "rust" },
		{ "go", "package main\n\n"
			"import \"fmt\"\n\n"
			"func main() {\n"
			"\tname := \"go\"\n"
			"\tfmt.Println(name)\n"
			"}\n", true, "go" },
		{ "bash", "#!/bin/bash\n"
			"for f in *.log; do\n"
			"  grep -n error \"$f\" | head -5\n"
			"done\n", true, "bash" },
		{ "shell commands", "cd project\n"
			"git pull --rebase\n"
			"npm install\n", true, "bash" },
		{ "html", "<!DOCTYPE html>\n"
			"<html>\n"
			"  <body>\n"
			"    <div class=\"box\">Hi</div>\n"
			"  </body>\n"
			"</html>\n", true, "html" },
		{ "css", ".button {\n"
			"  color: #fff;\n"
			"  padding: 4px 8px;\n"
			"}\n", true, "css" },
		{ "sql", "SELECT id, name\n"
			"FROM users\n"
			"WHERE age > 18\n"
			"ORDER BY name;\n", true, "sql" },
		{ "unknown language", "x = 1\n"
			"y = 2\n", true, "" },
		{ "russian prose", "Привет! Как дела?\n"
			"Я сегодня весь день дома.\n"
			"Позвони, когда сможешь.\n", false },
		{ "russian list", "Купить:\n"
			"- молоко (2 л);\n"
			"- хлеб;\n"
			"- сыр.\n", false },
		{ "english list", "Shopping list:\n"
			"- milk;\n"
			"- bread;\n"
			"- eggs.\n", false },
		{ "address", "Москва, ул. Ленина, д. 5, кв. 12\n"
			"Индекс 123456\n", false },
		{ "poem", "Roses are red,\n"
			"Violets are blue,\n"
			"Sugar is sweet,\n"
			"And so are you.\n", false },
		{ "single line", "int x = foo(1);", false },
		{ "steps", "1. Open the settings\n"
			"2. Run npm install\n"
			"3. Restart the app\n", false },
		{ "chat", "use the button above\n"
			"ok thanks\n", false },
		{ "link", "Look at this https://example.com/?a=1&b=2\n"
			"Pretty cool, right?\n", false },
	};
	auto result = QStringList();
	for (const auto &one : cases) {
		const auto text = QString::fromUtf8(one.text);
		const auto name = QString::fromUtf8(one.name);
		if (LooksLikeCode(text) != one.code) {
			result.push_back(name + QStringLiteral(": code check"));
		} else if (one.code) {
			const auto language = DetectLanguage(text);
			if (language != QString::fromUtf8(one.language)) {
				result.push_back(name + QStringLiteral(": language ")
					+ (language.isEmpty() ? QStringLiteral("none") : language));
			}
		}
	}
	return result;
}

} // namespace WhiteFeatures::CodePaste
