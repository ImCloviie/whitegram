// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QJsonObject>
#include <QtCore/QPoint>
#include <QtCore/QRect>
#include <QtCore/QSize>
#include <QtCore/QString>
#include <QtGui/QColor>

#include <vector>

// Only Qt here: the test of this file builds without the client.
namespace WhiteFeatures::MiniGames {

enum class ViewMode {
	Full,
	Side,
	Float,
};

enum class Backdrop {
	Theme,
	Glass,
	Custom,
};

inline constexpr auto kGlassMin = 60;
inline constexpr auto kGlassMax = 100;
inline constexpr auto kBoardPresets = 5;
inline constexpr auto kMinesPresets = 3;
inline constexpr auto kRadiusMax = 3;
// Smallest side of a minesweeper cell and of a chess square, unscaled.
inline constexpr auto kMinCell = 23;
inline constexpr auto kMinSquare = 28;

// How the games look; an invalid color means "take it from the theme".
struct Look {
	Backdrop backdrop = Backdrop::Theme;
	// Density of the glass backdrop in percent.
	int glass = 85;
	QColor bg;
	QColor accent;
	// Index of a ready board, -1 for the two own colors below.
	int board = 0;
	QColor light;
	QColor dark;
	// Pieces without the contrast outline.
	bool flat = false;
	int mines = 0;
	// Rounding of cells and buttons, 0 is square.
	int radius = 2;
	// The chess column with the players and the moves: left of the board.
	bool columnLeft = false;
	// A chess move may be set while the opponent thinks.
	bool premove = true;
	// Grades of the moves, the scale and the hints of the engine.
	bool analysis = true;
};

// Kept in tdata/mini_games.json.
struct Prefs {
	ViewMode mode = ViewMode::Full;
	int sideWidth = 0;
	QRect floating;
	QString minesLevel = QString::fromLatin1("easy");
	// Best time of the single game in seconds, by level.
	QJsonObject best;
	// The name and the results are shown to others in the leaderboards.
	bool leaderboard = true;
	Look look;
};

// A row of a leaderboard (backend/src/games/leaderboard.js).
struct LeaderRow {
	int rank = 0;
	quint64 userId = 0;
	QString name;
	// Wins, or seconds of the best single minesweeper game.
	int score = 0;
	int losses = 0;
};

struct Leaders {
	QString board;
	int total = 0;
	std::vector<LeaderRow> rows;
	// The own row, rank 0 when the account is not in the table.
	LeaderRow me;
	bool visible = false;
};

// Rows without a place, an account or a name are dropped.
[[nodiscard]] Leaders ParseLeaders(const QJsonObject &data);

// Anything broken or missing in the file becomes the default value.
[[nodiscard]] Prefs PrefsFromJson(const QByteArray &json);
[[nodiscard]] QByteArray PrefsToJson(const Prefs &prefs);

struct BoardColors {
	QColor light;
	QColor dark;
};

// Index 0 is "from the theme": it has no colors of its own.
[[nodiscard]] BoardColors BoardPreset(int index);

struct MinesColors {
	QColor tile;
	QColor open;
	QColor ink;
	QColor numbers[8];
};

// Index 0 is "from the theme": it has no colors of its own.
[[nodiscard]] MinesColors MinesPreset(int index);

[[nodiscard]] double Contrast(QColor a, QColor b);
// A near white or a near black text color, whichever reads better.
[[nodiscard]] QColor ReadableOn(QColor bg);
// The color itself, or one moved towards the readable text color.
[[nodiscard]] QColor Legible(QColor color, QColor bg);

// How a field of cells is shown in an area of the panel.
struct Fit {
	int cell = 0;
	// Columns are drawn as rows: a wide field in a tall area.
	bool turned = false;
	// Size of the whole field in pixels, after the turn.
	QSize content;
	// How far the field scrolls; zero when it fits.
	QPoint reach;
};
// The cell is never smaller than the minimum: what is left scrolls.
[[nodiscard]] Fit FitField(QSize cells, QSize area, int minimum, int maximum);

// Query of the long poll: the server refuses a negative "since".
[[nodiscard]] QString PollQuery(int version);

enum class Fate {
	// The error says nothing about the room.
	Keep,
	// The room changed without us: its state must be asked again.
	Refetch,
	// The room does not exist for us anymore.
	Gone,
};

[[nodiscard]] Fate FateOfError(const QString &code);

// A room that can be neither played nor looked at: it leaves the screen.
[[nodiscard]] bool DeadRoom(const QString &status, bool known);

} // namespace WhiteFeatures::MiniGames
