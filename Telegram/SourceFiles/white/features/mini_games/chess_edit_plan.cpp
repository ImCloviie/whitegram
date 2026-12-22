// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/mini_games/chess_edit_plan.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace WhiteFeatures::MiniGames::Chess {
namespace {

constexpr auto kIntro = 4.;
constexpr auto kLatestDrop = 24.;
constexpr auto kSlot = 2.;
constexpr auto kAccentFlight = 2.;
constexpr auto kAccentSlot = 4.;
constexpr auto kAccentHold = 1.;
constexpr auto kBlastFinale = 12.;
constexpr auto kSkyFinale = 15.;
constexpr auto kQuietFinale = 5.;
constexpr auto kCard = 5.;
constexpr auto kOpeningPlies = 4;
constexpr auto kAccentScore = 35;
constexpr auto kAccentGap = 3;
constexpr auto kGreatScore = 80;
constexpr auto kGreatGap = 2;
constexpr auto kMostAccents = 6;
constexpr auto kNotableScore = 15;
// Only a sacrifice or a promotion is worth more than the mate itself.
constexpr auto kMateScore = 55;
// A sacrifice gives away at least this much, in centipawns.
constexpr auto kSacrifice = 200;
constexpr int kValue[] = { 0, 100, 320, 330, 500, 900, 10000 };

using Cells = std::array<Cell, 64>;

[[nodiscard]] Cells CellsOf(const Position &position) {
	auto result = Cells();
	for (auto i = 0; i != 64; ++i) {
		result[i] = position.at(i);
	}
	return result;
}

[[nodiscard]] Color Other(Color color) {
	return (color == Color::White) ? Color::Black : Color::White;
}

[[nodiscard]] bool Attacks(const Cells &cells, int from, int to) {
	const auto dx = (to % 8) - (from % 8);
	const auto dy = (to / 8) - (from / 8);
	const auto ax = std::abs(dx);
	const auto ay = std::abs(dy);
	if (from == to) {
		return false;
	}
	const auto cell = cells[from];
	const auto clear = [&] {
		const auto step = ((dx > 0) - (dx < 0)) + 8 * ((dy > 0) - (dy < 0));
		for (auto i = from + step; i != to; i += step) {
			if (cells[i].piece != Piece::None) {
				return false;
			}
		}
		return true;
	};
	switch (cell.piece) {
	case Piece::Pawn:
		return (ax == 1) && (dy == ((cell.color == Color::White) ? 1 : -1));
	case Piece::Knight: return (ax * ay == 2);
	case Piece::Bishop: return (ax == ay) && clear();
	case Piece::Rook: return (!ax || !ay) && clear();
	case Piece::Queen: return (ax == ay || !ax || !ay) && clear();
	case Piece::King: return (std::max(ax, ay) == 1);
	case Piece::None: break;
	}
	return false;
}

[[nodiscard]] bool Attacked(const Cells &cells, int square, Color by) {
	for (auto i = 0; i != 64; ++i) {
		if (cells[i].color == by && Attacks(cells, i, square)) {
			return true;
		}
	}
	return false;
}

// What the side wins by taking on the square, both take with the cheapest.
[[nodiscard]] int Exchange(Cells cells, int square, Color by) {
	auto cheapest = -1;
	for (auto i = 0; i != 64; ++i) {
		const auto fits = (cells[i].color == by)
			&& Attacks(cells, i, square);
		if (fits
			&& (cheapest < 0
				|| (kValue[int(cells[i].piece)]
					< kValue[int(cells[cheapest].piece)]))) {
			cheapest = i;
		}
	}
	if (cheapest < 0) {
		return 0;
	}
	const auto prize = kValue[int(cells[square].piece)];
	cells[square] = cells[cheapest];
	cells[cheapest] = Cell();
	return std::max(prize - Exchange(cells, square, Other(by)), 0);
}

[[nodiscard]] bool Sacrifice(const Record &record, int index) {
	const auto move = record.moves[index];
	const auto &after = record.positions[index + 1];
	const auto cell = after.at(move.to);
	if (cell.piece == Piece::Pawn
		|| cell.piece == Piece::King
		|| move.promo != Piece::None) {
		return false;
	}
	const auto replies = after.legalMoves();
	const auto taken = std::any_of(
		replies.begin(),
		replies.end(),
		[&](Move reply) { return reply.to == move.to; });
	const auto lost = Exchange(CellsOf(after), move.to, after.turn());
	return taken
		&& (lost - kValue[int(record.taken[index])] >= kSacrifice);
}

[[nodiscard]] Mark MarkOf(Grade grade) {
	switch (grade) {
	case Grade::Best: return Mark::Best;
	case Grade::Excellent: return Mark::Excellent;
	case Grade::Good: return Mark::Good;
	case Grade::Inaccuracy: return Mark::Inaccuracy;
	case Grade::Mistake: return Mark::Mistake;
	case Grade::Blunder: return Mark::Blunder;
	}
	return Mark::Good;
}

// How much a move is worth to be shown slowly.
[[nodiscard]] int ScoreOf(const Record &record, Mark mark, int index) {
	const auto move = record.moves[index];
	const auto &before = record.positions[index];
	auto result = 0;
	switch (mark) {
	case Mark::Brilliant: result += 100; break;
	case Mark::Great: result += 50; break;
	case Mark::Blunder: result += 45; break;
	case Mark::Mistake: result += 20; break;
	default: break;
	}
	switch (record.taken[index]) {
	case Piece::Queen: result += 45; break;
	case Piece::Rook: result += 30; break;
	case Piece::Bishop:
	case Piece::Knight: result += 20; break;
	case Piece::Pawn: result += 15; break;
	default: break;
	}
	if (move.promo != Piece::None) {
		result += 80;
	}
	if (TakenSquare(before, move) != move.to
		&& record.taken[index] != Piece::None) {
		result += 40; // En passant.
	}
	if (StepsOf(before, move).size() > 1) {
		result += 25;
	}
	if (record.positions[index + 1].inCheck()) {
		result += 20;
	}
	return result;
}

[[nodiscard]] bool Poor(Mark mark) {
	return (mark == Mark::Inaccuracy)
		|| (mark == Mark::Mistake)
		|| (mark == Mark::Blunder);
}

// The best move that is not a mistake, the later one of equal moves.
[[nodiscard]] int HeroOf(
		const std::vector<int> &scores,
		const std::vector<Mark> &marks,
		bool mate) {
	const auto count = int(scores.size());
	auto result = -1;
	auto best = -1;
	for (auto i = 0; i != count; ++i) {
		const auto last = mate && (i + 1 == count);
		const auto score = (Poor(marks[i]) ? 0 : (scores[i] + 1))
			+ (last ? kMateScore : 0);
		if (score >= best) {
			best = score;
			result = i;
		}
	}
	return result;
}

struct Slots {
	double quiet = kSlot;
	double notable = kSlot;
};

[[nodiscard]] EditPlan Layout(
		const std::vector<int> &scores,
		const std::vector<bool> &accents,
		Slots slots,
		int hero,
		Finish finish) {
	auto result = EditPlan{
		.hero = hero,
		.mate = (finish != Finish::Quiet),
	};
	auto land = kIntro - kSlot + 1.;
	auto hold = 0.;
	for (auto i = 0; i != int(scores.size()); ++i) {
		auto shot = EditShot{ .accent = accents[i] };
		if (i == hero) {
			const auto from = land + std::exchange(hold, 0.) + 1.;
			result.title = std::ceil(from / 2.) * 2.;
			land = result.title + kTitleBeats;
			// The flight of an accent begins right after the title.
			land -= shot.accent ? (kAccentSlot - kAccentFlight) : 0.;
		}
		if (shot.accent) {
			// The strong beat of a pair.
			shot.land = std::ceil((land + kAccentSlot) / 2.) * 2.;
			shot.start = shot.land - kAccentFlight;
			result.drop = result.drop ? result.drop : shot.land;
			hold = kAccentHold;
		} else {
			const auto slot = (scores[i] >= kNotableScore)
				? slots.notable
				: slots.quiet;
			const auto from = land + std::exchange(hold, 0.);
			shot.land = from + slot;
			shot.start = shot.land - std::min(slot * 0.6, 1.);
		}
		land = shot.land;
		result.shots.push_back(shot);
	}
	result.finale = std::ceil(land) + 2.;
	result.card = result.finale + ((finish == Finish::Sky)
		? kSkyFinale
		: (finish == Finish::Blast)
		? kBlastFinale
		: kQuietFinale);
	result.end = result.card + kCard;
	// The music does not wait for a late accent.
	result.drop = result.drop
		? std::min(result.drop, kLatestDrop)
		: kIntro;
	return result;
}

} // namespace

std::vector<Mark> MarksOf(
		const Record &record,
		const std::vector<Line> &lines) {
	auto result = std::vector<Mark>();
	for (auto i = 0; i != int(record.moves.size()); ++i) {
		const auto move = record.moves[i];
		const auto played = -lines[i + 1].score;
		const auto loss = LossOf(lines[i].score, played);
		const auto grade = GradeOf(loss, move == lines[i].best);
		const auto exact = (grade == Grade::Best);
		const auto sound = exact || (grade == Grade::Excellent);
		const auto over = record.positions[i + 1].legalMoves().empty();
		const auto wrong = i
			&& (result[i - 1] == Mark::Mistake
				|| result[i - 1] == Mark::Blunder);
		const auto retake = i && (record.moves[i - 1].to == move.to);
		const auto chance = WinChance(played);
		// Giving up a queen is no feat when any move wins.
		const auto hard = exact || (WinChance(lines[i].score) < 90.);
		if (over) {
			result.push_back(Mark::Best);
		} else if (record.positions[i].legalMoves().size() == 1) {
			result.push_back(Mark::Forced);
		} else if (sound
			&& hard
			&& chance >= 45.
			&& Sacrifice(record, i)) {
			result.push_back(Mark::Brilliant);
		} else if (exact && wrong && !retake && chance >= 50.) {
			result.push_back(Mark::Great);
		} else if (i < kOpeningPlies && loss <= kGradeLoss[2]) {
			result.push_back(Mark::Opening);
		} else {
			result.push_back(MarkOf(grade));
		}
	}
	return result;
}

EditPlan PlanEdit(
		const Record &record,
		const std::vector<Mark> &marks,
		Finish finish,
		double limit) {
	const auto mate = (finish != Finish::Quiet);
	const auto count = int(record.moves.size());
	auto scores = std::vector<int>();
	auto order = std::vector<int>();
	for (auto i = 0; i != count; ++i) {
		scores.push_back(ScoreOf(record, marks[i], i));
		order.push_back(i);
	}
	auto accents = std::vector<bool>(count, false);
	auto left = std::clamp(count / 6, 1, kMostAccents);
	if (mate && count) {
		accents.back() = true;
	}
	std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
		return scores[a] > scores[b];
	});
	for (const auto index : order) {
		if (scores[index] < kAccentScore || !left) {
			break;
		}
		auto alone = true;
		const auto gap = (scores[index] >= kGreatScore)
			? kGreatGap
			: kAccentGap;
		const auto from = std::max(index - gap + 1, 0);
		const auto till = std::min(index + gap, count);
		for (auto i = from; i != till; ++i) {
			alone = alone && !accents[i];
		}
		if (alone) {
			accents[index] = true;
			--left;
		}
	}
	const auto hero = HeroOf(scores, marks, mate);
	auto slots = Slots();
	auto result = Layout(scores, accents, slots, hero, finish);
	// Enough steps to put any game into the limit, the quiet moves first.
	for (auto i = 0; i != 24 && result.end > limit; ++i) {
		auto &slot = (slots.quiet * 2. > slots.notable)
			? slots.quiet
			: slots.notable;
		slot /= 2.;
		result = Layout(scores, accents, slots, hero, finish);
	}
	return result;
}

Feat FeatOf(
		const Record &record,
		const std::vector<Mark> &marks,
		int index) {
	const auto move = record.moves[index];
	const auto &before = record.positions[index];
	const auto &after = record.positions[index + 1];
	const auto taken = record.taken[index];
	if (after.inCheck() && after.legalMoves().empty()) {
		return Feat::Mate;
	} else if (marks[index] == Mark::Brilliant) {
		return Feat::Sacrifice;
	} else if (move.promo != Piece::None) {
		return Feat::Promotion;
	} else if (taken != Piece::None
		&& TakenSquare(before, move) != move.to) {
		return Feat::EnPassant;
	} else if (taken == Piece::Queen) {
		return Feat::QueenTaken;
	} else if (!Poor(marks[index]) && Threats(after, move.to).size() > 1) {
		return Feat::Fork;
	} else if (StepsOf(before, move).size() > 1) {
		return Feat::Castling;
	} else if (after.inCheck()) {
		return Feat::Check;
	}
	return (marks[index] == Mark::Great) ? Feat::Great : Feat::Best;
}

FeatName NameOf(Feat feat, Piece piece) {
	struct Name {
		const char *whose;
		const char *with;
		const char *en;
	};
	static constexpr Name kNames[] = {
		{ "", "", "" },
		{ "пешки", "пешкой", "pawn" },
		{ "коня", "конём", "knight" },
		{ "слона", "слоном", "bishop" },
		{ "ладьи", "ладьёй", "rook" },
		{ "ферзя", "ферзём", "queen" },
		{ "короля", "королём", "king" },
	};
	const auto &name = kNames[int(piece)];
	const auto en = std::string(name.en);
	switch (feat) {
	case Feat::Mate:
		return { std::string("мат ") + name.with, en + " checkmate" };
	case Feat::Sacrifice:
		return { std::string("жертва ") + name.whose, en + " sacrifice" };
	case Feat::Promotion: return { "превращение пешки", "promotion" };
	case Feat::EnPassant: return { "взятие на проходе", "en passant" };
	case Feat::QueenTaken: return { "ферзь взят", "queen captured" };
	case Feat::Fork:
		return { std::string("вилка ") + name.with, en + " fork" };
	case Feat::Castling: return { "рокировка", "castling" };
	case Feat::Check:
		return { std::string("шах ") + name.with, en + " check" };
	case Feat::Great:
		return { std::string("отличный ход ") + name.with, "great " + en };
	case Feat::Best:
		return { std::string("сильный ход ") + name.with, "strong " + en };
	}
	return {};
}

std::vector<Step> StepsOf(const Position &before, Move move) {
	auto result = std::vector<Step>{ { move.from, move.to } };
	const auto king = (before.at(move.from).piece == Piece::King);
	if (king && std::abs(move.to - move.from) == 2) {
		const auto right = (move.to > move.from);
		result.push_back({
			right ? (move.to + 1) : (move.to - 2),
			right ? (move.to - 1) : (move.to + 1),
		});
	}
	return result;
}

int TakenSquare(const Position &before, Move move) {
	if (before.at(move.to).piece != Piece::None) {
		return move.to;
	}
	const auto pawn = (before.at(move.from).piece == Piece::Pawn);
	return (pawn && (move.from % 8 != move.to % 8))
		? ((move.from / 8) * 8 + (move.to % 8))
		: -1;
}

std::vector<int> Threats(const Position &position, int square) {
	const auto cells = CellsOf(position);
	const auto own = cells[square].color;
	auto result = std::vector<int>();
	for (auto i = 0; i != 64; ++i) {
		const auto piece = cells[i].piece;
		if (piece == Piece::None || cells[i].color == own) {
			continue;
		} else if (piece == Piece::King) {
			// Any check, a discovered one as well.
			if (Attacked(cells, i, own)) {
				result.push_back(i);
			}
		} else if (Attacks(cells, square, i)
			&& (kValue[int(piece)] > kValue[int(cells[square].piece)]
				|| !Attacked(cells, i, Other(own)))) {
			result.push_back(i);
		}
	}
	return result;
}

std::vector<int> ClosedAround(const Position &position, Color king) {
	auto cells = CellsOf(position);
	const auto square = position.kingSquare(king);
	auto result = std::vector<int>();
	if (square < 0) {
		return result;
	}
	// The king does not hide the squares behind it from a check.
	cells[square] = Cell();
	for (auto i = 0; i != 64; ++i) {
		const auto beside = std::max(
			std::abs(i % 8 - square % 8),
			std::abs(i / 8 - square / 8)) == 1;
		if (beside
			&& cells[i].piece == Piece::None
			&& Attacked(cells, i, Other(king))) {
			result.push_back(i);
		}
	}
	return result;
}

} // namespace WhiteFeatures::MiniGames::Chess
