// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#pragma once

#include "white/features/mini_games/mini_games_api.h"
#include "white/features/mini_games/mini_games_body.h"

class PeerData;

namespace WhiteFeatures::MiniGames {

// The choice of a game and the settings of a new one.
class LobbyWidget final : public BodyWidget {
public:
	LobbyWidget(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

private:
	struct Label {
		QRect rect;
		QString text;
		int size = 0;
		bool bold = false;
		bool dim = false;
		bool centered = false;
	};
	using Options = std::vector<std::pair<QString, QString>>;

	void relayout() override;
	void paintContent(QPainter &p, const Palette &palette) override;
	void paintOver(QPainter &p, const Palette &palette) override;

	[[nodiscard]] QRect column() const;
	[[nodiscard]] PeerData *target() const;
	void addLabel(int &top, const QString &text, int size, bool bold);
	void addCard(
		int &top,
		const QString &title,
		const QString &about,
		const QString &setup);
	void addChips(
		int &top,
		const QString &title,
		const Options &options,
		QString *value);
	void addWide(int &top, Button button);
	void layoutLobby(int &top);
	void layoutSetup(int &top);
	void layoutTarget(int &top);
	void chooseChat();
	void sendInvite();
	[[nodiscard]] QJsonObject inviteParams() const;

	std::vector<Label> _labels;
	std::vector<Room> _rooms;
	QString _clock = u"5+3"_q;
	QString _color = u"random"_q;
	QString _mode = u"race"_q;
	QString _level;
	bool _serverDown = false;
	bool _sending = false;

};

} // namespace WhiteFeatures::MiniGames
