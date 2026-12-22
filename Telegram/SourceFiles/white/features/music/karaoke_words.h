/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QHash>
#include <QtCore/QSet>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtGui/QColor>

#include <algorithm>
#include <vector>

// What a sung word is about: the karaoke picks its widgets, notifications and word colours by it.
namespace Whitegram::Music::Words {

enum Category {
	kNoCategory = 0,
	kSnow,
	kAlone,
	kNight,
	kWords,
	kFriends,
	kAnger,
	kQueen,
	kFace,
	kSwear,
	kLove,
	kHealth,
	kRain,
	kTears,
	kMemory,
	kEnemy,
	kGrave,
	kRoad,
	kForever,
	kSleep,
	kMorning,
	kWish,
	kNear,
	kLost,
	kCalls,
	kRun,
	kDance,
	kNumber,
	kDate,
	kTime,
	kMoney,
	kSpeed,
	kFire,
	kSecret,
	kMoon,
	kSun,
	kSea,
	kDark,
	kTired,
	kCategoryCount,
};

struct CategoryInfo {
	int id = 0;
	// A stem is the beginning of a word, "stem=" is the whole word, "-stem" is a beginning that means something else.
	const char *stems = nullptr;
	QColor accent;
};

// Finds the meaning of a word by its beginning, the longest known one wins.
class StemIndex final {
public:
	// What find() answers for a beginning that is listed as an exception.
	static constexpr auto kExcept = -1;

	void add(int id, const char *stems) {
		for (auto text : QString::fromUtf8(stems).split(QChar(u' '), Qt::SkipEmptyParts)) {
			auto stem = Stem{ .id = id };
			if (text.startsWith(QChar(u'-'))) {
				stem.id = kExcept;
				text.remove(0, 1);
			}
			if (text.endsWith(QChar(u'='))) {
				stem.exact = true;
				text.chop(1);
			}
			stem.text = text;
			_stems[text[0]].push_back(std::move(stem));
		}
	}

	// 0 for an unknown word; the word goes through Lyrics::NormalizedWord first.
	[[nodiscard]] int find(const QString &normalized) const {
		if (normalized.size() < 3) {
			return 0;
		} else if (const auto i = _cache.constFind(normalized); i != _cache.cend()) {
			return *i;
		} else if (_cache.size() > 4096) {
			_cache.clear();
		}
		auto best = (const Stem*)nullptr;
		if (const auto i = _stems.constFind(normalized[0]); i != _stems.cend()) {
			for (const auto &stem : *i) {
				if ((stem.exact ? (normalized == stem.text) : normalized.startsWith(stem.text))
					&& (!best || stem.text.size() > best->text.size())) {
					best = &stem;
				}
			}
		}
		return *_cache.insert(normalized, best ? best->id : 0);
	}

private:
	struct Stem {
		QString text;
		int id = 0;
		bool exact = false;
	};
	// WHY: every tick asks for the same few words again, and the lists hold several hundred stems.
	mutable QHash<QString, int> _cache;
	QHash<QChar, std::vector<Stem>> _stems;

};

[[nodiscard]] inline const std::vector<CategoryInfo> &Categories() {
	static const auto result = std::vector<CategoryInfo>{
		{ kSwear, "матом= матюг матюк сука= суки= суку= сучк бля= бляд блят хуй хуе хуя хуи пизд ебат ебан ебал ебаш ебет ебу= еба= заеб наеб проеб выеб отъеб "
			"fuck motherf shit= shits shitty bullshit bitch", QColor(255, 80, 96) },
		{ kTears, "слез -слезай -слезть -слезал -слезли плач -плачу= плак -плакат рыда груст печал тоск тоску скуча скучн -скученн "
			"tear= tears cry= crying cries= cried= weep sad= sadness sorrow heartbr", QColor(140, 180, 255) },
		{ kFace, "лицо= лица= лице= лицом= лицу= личик глаз -глазур -глазет улыб взгляд губы= губам губах губами ресниц "
			"face= faces= eyes= eye= smile smiling lips=", QColor(255, 140, 200) },
		{ kAnger, "злиш злюсь злит злимся злая злой= злые= злость злоб бесиш бесит бесят взбеш ненавиж ненавид ненавис ярост гнев драк ругат ругае руган "
			"орешь орет= кричи крича кричу= крик скандал hate= hates= hated= hating angry anger= rage= mad= scream", QColor(255, 60, 80) },
		{ kQueen, "цариц королева= королеву= королевы= королеве= королевой принцесс корона= корону= короны= короне= queen princess crown", QColor(150, 200, 255) },
		{ kSnow, "снег снеж зима= зиму= зимы= зиме= зимой зимн мороз -морожен холод -холодильн лед= льда= льду= льдом= льды= ледян вьюг метел сугроб "
			"winter snow frost ice= icy= cold= freez", QColor(170, 215, 255) },
		{ kMoon, "луна= луну= луны= луне= луной лунн полнолун планет космос космич вселенн орбит moon -moonshine lunar planet universe galaxy orbit", QColor(205, 195, 255) },
		{ kFire, "огонь= огня= огне= огнем= огню= горю= горишь горит= горим= горят горел= горела= горело= гореть сгора сгорю сгорел сгорит сгорим сгори "
			"пламя пламен пожар костер= костра= костре= костры= костров пепел пепла пепле= fire= fires= burn flame blaze ashes=", QColor(255, 150, 70) },
		{ kMoney, "деньг денег= деньжат бабки= бабок= бабло бабла= кэш наличк наличн купюр доллар рубл миллион миллиард богат -богатыр зарплат бриллиант "
			"money= cash= dollar rich= racks= million billion diamond", QColor(130, 225, 150) },
		{ kSpeed, "скорост гоню= гоним= гонк гонщ тачк тачил мотор трасс -трассир педал газу= speed -speechl driving drivin engine highway racing" },
		{ kSecret, "секрет -секретар тайн тайком ложь= лжи= ложью лжеш лжет= лгал лгать лгун вранье вранья= врешь врет= врал обман пароль пароли secret lies= lying= liar password" },
		{ kDate, "завтра= завтрашн вчера= вчерашн календар январ феврал апрел сентябр октябр ноябр декабр понедельник вторник четверг пятниц суббот воскресенье= воскресень= "
			"tomorrow yesterday calendar monday tuesday thursday friday saturday sunday january february october november december" },
		{ kDark, "тьма= тьмы= тьме= тьму= тьмой мрак темнот демон дьявол призрак призрач кошмар darkness demon devil ghost= ghosts= hell= nightmare", QColor(170, 130, 235) },
		{ kNight, "ночь= ночи= ночей= ночам ночах ночью= ночк ночн полноч полуноч звезд созвезд night= nights= midnight tonight star= stars= starlight", QColor(175, 150, 255) },
		{ kMorning, "утро= утра= утром= утру= утрен рассвет восход просып проснус проснеш проснул проснись проснет morning sunrise dawn= wake= waking", QColor(255, 205, 130) },
		{ kSun, "солнц солнеч лето= лета= летом= летн жара= жару= жары= пляж загар sun= sunny sunshine sunlight summer beach", QColor(255, 210, 110) },
		{ kSea, "море= моря= морю= морем= морск океан волны= волна= волной= волнам волнах волнами прибой причал якор корабл -кораблекр ocean sea= seas= waves= shore sail= sailing", QColor(120, 205, 235) },
		{ kRain, "дождь= дождя= дожди= дождем= дождю= дожде= дождик дождлив ливень= ливни= ливня= ливнем= гроза= грозы= грозу= грозой осень= осени= осенн гром= грома= тучи= туча= туч= тучами зонт "
			"rain= rains= raining rainy= raindrop storm thunder", QColor(140, 180, 255) },
		{ kFriends, "друг= друга= другу= другом= друзь друзе друже= дружб подруг подруж братан братв братья= братьев пацан friend homie", QColor(255, 130, 200) },
		{ kCalls, "пропущенн позвон звоню= звониш звонит= звонил звони= звонок звонк -звонкий -звонкая -звонко перезвон трубк телефон гудок= гудки= гудков call= calls= calling phone" },
		{ kWords, "сказать= сказал скажи= скажу= скажеш скажет= слова= слово= слов= словам напиш написа пишу= пишеш пишет= письм сообщен смс смск "
			"word= words= text= texts= texting message letters=" },
		{ kLove, "люблю= любл любов любви= любить любим любиш любит люби= влюб полюб поцел целуй целуе целуя целова нежн милая= милый= милое= милой= мило= сердц сердеч "
			"love loving kiss darling sweetheart heart= hearts= cute=", QColor(255, 150, 210) },
		{ kHealth, "болен= больна= больны= больно больной больную боль= боли= болью= болит= болею= болезн рана= раны= рану= ранен ранил таблет препарат лекарств врач= врача= врачи= врачу= доктор "
			"пульс больниц кровь= крови= кровью= кровав sick= pain= pains= painful pill= pills= meds= hospital doctor hurt= hurts= hurting blood= bleed medicine" },
		{ kMemory, "помню= помниш помнит= помни= помнить вспомин вспомн воспомин память= памяти= памятью= фото= фотк фотограф снимок= снимки= снимке= забыл забыть= забуд забыва "
			"remember memory memories photo -photosh picture forget forgot" },
		{ kEnemy, "враг врага врагу враги враж -вражин прицел мишен цель= цели= целью= enemy enemies target rival" },
		{ kGrave, "могил кладбищ гроб= гробу= гроба= похорон смерт умер= умерл умру= умира умрем= умрет= умрешь= умереть мертв погиб "
			"grave= graves= graveyard coffin funeral death= dead= die= dies= died= dying= suicide" },
		{ kRoad, "дорога= дороги= дороге= дорогу= дорог= дорогам дорогах дорожк путь= пути= путем= путник маршрут шоссе домой= поезд вокзал перрон самолет аэропорт "
			"road= roads= route highway journey train= trains= airport" },
		{ kForever, "навечно= вечно= вечност вечный= вечная= вечной навсегда= бесконечн вовек forever= eternal eternity infinite infinity endless always=" },
		{ kSleep, "спит= сплю= спать= спишь= спим= спят= спал= спала= спи= усну= уснул уснут уснеш заснул засну засып сон= сны= сна= снов= снах= снами= снится= снишься приснил кровать= кровати= "
			"разбуд разбуж бессон sleep asleep awake= insomnia" },
		{ kWish, "желани мечт надежд надеюс надеят загадай загадал wish dream hope= hopes= hoping" },
		{ kNear, "рядом= вместе= обним обнять обня обнял объят близко= ближе= near= together= closer= close= hug= hugs= arms=" },
		{ kLost, "потерял потеря= теряю= теряем ищу= ищем= ищешь= искал искать найти= найду= найдеш найди= смысл заблуд lost= losing= search meaning= find= finding" },
		{ kRun, "бежать= бежим= бежит= бежал бегу= бегут= беги= бегом= убега убежа убегу сбежа сбежи сбегу побег= побега= run= runs= running runnin= runaway ran=" },
		{ kDance, "танц танец= музык песн пою= поем= пой= петь= поет= спой= мелод гитар струн ритм= ритма= ритме= аккорд припев "
			"dance dancing dancin music= song= songs= sing= singing melody guitar rhythm beat= beats=" },
		{ kTime, "время= времени= времен= часы= часов= час= часа= минут секунд жду= ждал ждать= ждет= ждут= ждешь= дождус ожидан time= times= clock minute hour= hours= wait= waiting waited" },
		{ kAlone, "одинок одиноч никого= пусто= пустот пустой= пустая= пустые= пустую= alone= lonely loneliness nobody empty=" },
		{ kTired, "устал= устала= устали= усталост усталы устаю= выдох -выдохн обессил tired= exhausted= burnout" },
	};
	return result;
}

[[nodiscard]] inline const CategoryInfo *FindCategory(int id) {
	for (const auto &info : Categories()) {
		if (info.id == id) {
			return &info;
		}
	}
	return nullptr;
}

// The category of one word without its neighbours; the word goes through Lyrics::NormalizedWord first.
[[nodiscard]] inline int WordCategory(const QString &normalized) {
	static const auto index = [] {
		auto result = StemIndex();
		for (const auto &info : Categories()) {
			result.add(info.id, info.stems);
		}
		return result;
	}();
	return std::max(index.find(normalized), int(kNoCategory));
}

[[nodiscard]] inline QSet<QString> WordSet(const char *words) {
	const auto list = QString::fromUtf8(words).split(QChar(u' '));
	return QSet<QString>(list.begin(), list.end());
}

// "Not crying" is not about tears.
[[nodiscard]] inline bool IsNegation(const QString &normalized) {
	static const auto words = WordSet("не без нет ни not no never dont wont cant aint didnt without");
	return words.contains(normalized);
}

// The category of a word inside its line: "не люблю" is not about love, "я один" is about being alone, "один раз" is not.
[[nodiscard]] inline int LineWordCategory(const QStringList &normalized, int index) {
	// "Не забуду" is still about memory, "не люблю" is not about love.
	static const auto cancelled = QSet<int>{ kLove, kAlone, kNear, kTired, kHealth, kAnger, kFriends, kQueen, kEnemy };
	static const auto single = WordSet("один одна одни");
	static const auto beside = WordSet("я ты он она мы совсем снова опять остался осталась остаться остаюсь сижу здесь тут дома была был буду лишь");
	const auto at = [&](int i) {
		return (i >= 0 && i < normalized.size()) ? normalized[i] : QString();
	};
	const auto &word = normalized[index];
	const auto previous = at(index - 1);
	if (single.contains(word)) {
		const auto next = at(index + 1);
		return (!IsNegation(previous) && (beside.contains(previous) || beside.contains(next)))
			? kAlone
			: kNoCategory;
	}
	const auto result = WordCategory(word);
	return (cancelled.contains(result) && IsNegation(previous)) ? int(kNoCategory) : result;
}

} // namespace Whitegram::Music::Words
