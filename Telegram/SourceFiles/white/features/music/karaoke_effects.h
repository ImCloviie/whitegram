/*
This file is part of Whitegram for Desktop, a Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "white/features/music/karaoke_words.h"

#include <array>
#include <map>

// Which sung words get a look of their own: one meaning per line, only where the word really says it.
namespace Whitegram::Music::Words {

// The first ones win when a line names several.
enum class Effect {
	None,
	Name,
	Broken,
	Blood,
	Love,
	Forever,
	Death,
	Grave,
	Vanish,
	Tears,
	Sad,
	Snow,
	Cold,
	Rain,
	Bolt,
	Fire,
	Angel,
	Gold,
	Sun,
	Star,
	Moon,
	Night,
	Sleep,
	Dark,
	Cut,
	Blast,
	Target,
	Anger,
	Crown,
	Diamond,
	Money,
	Sea,
	Fly,
	Rocket,
	Butterfly,
	Balloon,
	Dance,
	Music,
	Run,
	Leave,
	Flower,
	Skull,
	Smoke,
	Glass,
	Pill,
	Key,
	Chain,
	Car,
	Letter,
	Phone,
	Camera,
	Gift,
	Coffee,
	Dice,
	Idea,
	Eye,
	Circle,
	Number,
	Ready,
	Ask,
	Fool,
	Underline,
	Count,
};

[[nodiscard]] inline Effect WordEffect(const QString &normalized) {
	static const auto index = [] {
		auto result = StemIndex();
		const auto add = [&](Effect effect, const char *stems) {
			result.add(int(effect), stems);
		};
		add(Effect::Broken, "разбит разбил разбив осколк -осколков сломан сломал сломлен broken= shatter heartbr");
		add(Effect::Blood, "кровь= крови= кровью= кровав окровав blood= bloody bleed bleeding");
		add(Effect::Love, "люблю= любл любов любви= любить любим любиш любит люби= влюб полюб поцел целуй целуе целуя целова целую нежн сердц сердеч обним обнять обня обнял объят "
			"love= loves= loved= lover= lovers= loving kiss heart= hearts= sweetheart darling hug= hugs= hugging");
		add(Effect::Forever, "навечно= вечно= вечност вечный= вечная= вечной вечная= навсегда= бесконечн вовек forever= eternal eternity infinite infinity endless");
		add(Effect::Death, "смерт умер= умерл умру= умира умрем= умрет= умрешь= умереть мертв погиб death= dead= die= dies= died= dying=");
		add(Effect::Grave, "могил кладбищ гроб= гробу= гроба= похорон утон= утону утоп -утопи grave= graves= graveyard coffin funeral bury= buried= drown drowning");
		add(Effect::Vanish, "исчез раствор призрак призрач привиден тень= тени= тенью= тенями= пепел пепла пепле= прах= ghost ghosts= shadow shadows= vanish fade= fades= faded= fading= disappear ashes=");
		add(Effect::Tears, "слез -слезай -слезть -слезал -слезли плач -плачу= плачу= плачут плак -плакат рыда tear= tears cry= crying cries= cried= weep");
		add(Effect::Sad, "груст печал тоск тоску -тоскан одинок одиноч разлук sad= sadness sorrow lonely loneliness");
		add(Effect::Snow, "снег= снега= снегом= снегу= снеге= снегоп снежн снежин сугроб метел вьюг snow= snowflake snowing snowfall snowy=");
		add(Effect::Cold, "мороз -морожен холод -холодильн лед= льда= льду= льдом= льды= ледян замерз замерзн инеем= иней= cold= ice= icy= frost freez frozen");
		add(Effect::Rain, "дождь= дождя= дожди= дождем= дождю= дожде= дождик дождлив ливень= ливни= ливня= ливнем= rain= rains= raining rainy= raindrop");
		add(Effect::Bolt, "молни гроза= грозы= грозу= грозой гром= грома= громом= разряд= lightning thunder");
		add(Effect::Fire, "огонь= огня= огне= огнем= огню= горю= горишь горит= горим= горят горел= горела= горело= гореть сгора сгорю сгорел сгорит сгорим сгори "
			"пламя пламен пожар костер= костра= костре= костры= костров fire= fires= burn burning flame blaze");
		add(Effect::Angel, "ангел небес рай= рая= раю= раем= святая= святой= святы= святых= верую= вера= веру= вере= верой= бога= богу= молитв молюс молис angel heaven holy= pray= prayer praying");
		add(Effect::Gold, "мечт -мечте= мечте= надежд чудо= чудеса чудес волшебн желани желаний золот wish -wishy dream hope= hopes= magic= golden= gold= miracle");
		add(Effect::Sun, "солнц солнеч рассвет восход заря= зари= сия свет= света= светом= sun= sunny sunshine sunlight sunrise dawn= shine= shines= shining light= lights=");
		add(Effect::Star, "звезд созвезд искр -искрен star= stars= starlight sparkle sparks=");
		add(Effect::Moon, "луна= луну= луны= луне= луной лунн полнолун moon -moonsh moonlight");
		add(Effect::Night, "ночь= ночи= ночей= ночам ночах ночью= полноч полуноч night= nights= midnight tonight космос космич вселенн планет орбит universe galaxy planet orbit cosmos space=");
		add(Effect::Sleep, "спит= сплю= спать= спишь= спим= спят= спал= спала= спи= усну= уснул уснут уснеш заснул засну засып сон= сны= сна= снов= снах= снами= снится= снишься приснил бессон sleep asleep insomnia");
		add(Effect::Dark, "тьма= тьмы= тьме= тьму= тьмой мрак темнот демон дьявол кошмар ад= ада= аду= darkness demon devil hell= nightmare");
		add(Effect::Cut, "меч= мечи= мечом= мечей= нож= ножи= ножом= ножа= ножей= клинок клинк лезви порез резан sword swords= knife knives blade blades= slash");
		add(Effect::Blast, "взрыв взорв бомб -бомбеж boom= bang= explod explosion bomb= bombs= dynamite пистолет глок= глока= пушка= пушки= пушку= автомат= калаш pistol gun= guns= glock "
			"пуля= пули= пулю= пулей= пуль= выстрел стреля стрельн застрел расстрел bullet bullets= gunshot shoot shooting");
		add(Effect::Target, "враг= врага врагу враги врагов прицел мишен цель= цели= целью= enemy enemies target targets=");
		add(Effect::Anger, "сука= суки= суку= сучк бля= бляд блят хуй хуе хуя хуи пизд ебат ебан ебал ебаш ебет ебу= еба= заеб наеб проеб выеб отъеб "
			"fuck motherf shit= bullshit bitch злость злоб ненавиж ненавид ненавис ярост гнев бесиш бесит бесят взбеш hate= hates= hated= hating angry anger= rage=");
		add(Effect::Crown, "король= короля= королю= королем= короли= королев цариц царь= царя= корона= корону= короны= короне= короной= king= kings= queen queens= crown");
		add(Effect::Diamond, "бриллиант брилл алмаз diamond");
		add(Effect::Money, "деньг денег= деньжат бабки= бабок= бабло бабла= кэш наличк налик наличн купюр доллар баксы= баксов= миллионер миллиард money= cash= dollar dollars= bucks=");
		add(Effect::Sea, "море= моря= морю= морем= морск океан волны= волна= волной= волну= волнам волнах волнами прибой ocean sea= seas= waves= wave= shore");
		add(Effect::Fly, "лечу= летим= летит= летиш летят= лети= летай летать летал летящ взлет полет улета улечу= улетим= крыль -крыльц крыла= крылья крылат самолет fly= flies= flying plane= planes= airplane wings= wing=");
		add(Effect::Rocket, "ракет rocket");
		add(Effect::Butterfly, "бабочк бабочек butterfl");
		add(Effect::Balloon, "шарик= шарики= шариков= balloon");
		add(Effect::Dance, "танц танец= dance dances= dancing dancin dancer danse= danser");
		add(Effect::Music, "музык песн мелод гитар аккорд припев music= song= songs= melody guitar");
		add(Effect::Run, "бежать= бежим= бежит= бежал бегу= бегут= беги= бегом= убега убежа убегу сбежа сбежи сбегу побег= побега= скорост гоню= гоним= гонк мчит мчус "
			"run= runs= running runnin= runaway speed= racing=");
		add(Effect::Leave, "ухожу= уйду= уйти= ушел= ушла= ушли= уходи уходя прощай leave= leaves= leaving goodbye gone=");
		add(Effect::Flower, "роза= розы= розу= розами= розой= цветок цветк цветы= цветов= цветам букет rose= roses= flower flowers=");
		add(Effect::Skull, "череп= черепа= черепом= черепов= скелет кости= костей= костями= skull skeleton bones=");
		add(Effect::Smoke, "дым= дыма= дымом= дыму= курю= курит курим курил курить закур сигар smoke= smokes= smoking cigar cigarette");
		add(Effect::Glass, "бутыл водк водоч вино= вина= вином= виски= текил пиво= пьян бокал шампанск wine= beer= vodka drunk= whiskey champagne");
		add(Effect::Pill, "таблет пилюл лекарств антидепресс корвалол pill= pills= xanax percocet");
		add(Effect::Key, "ключ= ключи= ключа= ключей= ключик ключом= key= keys=");
		add(Effect::Chain, "цепь= цепи= цепью= цепей= цепями= цепочк оков кандал chain= chains= chained=");
		add(Effect::Car, "машин -машиналь тачк тачил мерс= мерседес бмв= бэха= ламбо порше= bmw= car= cars= porsche mercedes lambo");
		add(Effect::Letter, "письм конверт letter= letters=");
		add(Effect::Phone, "телефон звонок= звонк -звонкий -звонкая -звонко звоню= звонил позвон трубку= phone= phones= telephone");
		add(Effect::Camera, "фото= фотк фотограф снимок= снимки= снимке= камер -камердин photo= photos= camera");
		add(Effect::Gift, "подар -подарит gift= gifts=");
		add(Effect::Coffee, "кофе= coffee");
		add(Effect::Dice, "казино= кубики= азарт рулетк casino= dice= gambl");
		add(Effect::Idea, "идея= идеи= идею= лампочк idea= ideas=");
		add(Effect::Eye, "глаз -глазур -глазет -глазев взгляд взглян eyes= eye=");
		add(Effect::Circle, "круг= круга= кругу= кругами= круги= кольцо= кольца= кольцом= circle= circles= ring= rings=");
		add(Effect::Ready, "готов= готова= готовы= ready=");
		add(Effect::Ask, "зачем= почему= why=");
		add(Effect::Fool, "дура= дурак дуры= дуру= дурой= тупой= тупая= тупые= идиот глупый= глупая= глупо= stupid dumb= fool= fools= idiot");
		add(Effect::Underline, "первый= первая= первым= первой= первою= лучший= лучшая= лучшие= лучшее= лучшей= единственн");
		return result;
	}();
	return Effect(std::max(index.find(normalized), 0));
}

// 0 for a word that is not a number.
[[nodiscard]] inline int NumberValue(const QString &word) {
	if (word.isEmpty()) {
		return 0;
	}
	auto digits = true;
	for (const auto ch : word) {
		digits = digits && ch.isDigit();
	}
	if (digits) {
		const auto value = word.toInt();
		return (value >= 2 && value <= 100000) ? value : 0;
	}
	static const auto map = std::map<QString, int>{
		{ QString::fromUtf8("два"), 2 }, { QString::fromUtf8("две"), 2 }, { QString::fromUtf8("три"), 3 },
		{ QString::fromUtf8("четыре"), 4 }, { QString::fromUtf8("пять"), 5 }, { QString::fromUtf8("шесть"), 6 },
		{ QString::fromUtf8("семь"), 7 }, { QString::fromUtf8("восемь"), 8 }, { QString::fromUtf8("девять"), 9 },
		{ QString::fromUtf8("десять"), 10 }, { QString::fromUtf8("двенадцать"), 12 }, { QString::fromUtf8("пятнадцать"), 15 },
		{ QString::fromUtf8("двадцать"), 20 }, { QString::fromUtf8("тридцать"), 30 }, { QString::fromUtf8("сорок"), 40 },
		{ QString::fromUtf8("пятьдесят"), 50 }, { QString::fromUtf8("шестьдесят"), 60 }, { QString::fromUtf8("семьдесят"), 70 },
		{ QString::fromUtf8("восемьдесят"), 80 }, { QString::fromUtf8("девяносто"), 90 }, { QString::fromUtf8("сто"), 100 },
		{ QString::fromUtf8("тысяча"), 1000 }, { QString::fromUtf8("тысячи"), 1000 }, { QString::fromUtf8("миллион"), 1000000 },
		{ QString::fromUtf8("трое"), 3 }, { QString::fromUtf8("четверо"), 4 }, { QString::fromUtf8("пятеро"), 5 }, { QString::fromUtf8("сорока"), 40 }, { QString::fromUtf8("ста"), 100 }, { QString::fromUtf8("тысяч"), 1000 },
		{ QString::fromUtf8("two"), 2 }, { QString::fromUtf8("three"), 3 }, { QString::fromUtf8("four"), 4 }, { QString::fromUtf8("five"), 5 }, { QString::fromUtf8("six"), 6 }, { QString::fromUtf8("seven"), 7 },
		{ QString::fromUtf8("eight"), 8 }, { QString::fromUtf8("nine"), 9 }, { QString::fromUtf8("ten"), 10 }, { QString::fromUtf8("twelve"), 12 }, { QString::fromUtf8("twenty"), 20 },
		{ QString::fromUtf8("fifty"), 50 }, { QString::fromUtf8("hundred"), 100 }, { QString::fromUtf8("thousand"), 1000 }, { QString::fromUtf8("million"), 1000000 },
	};
	const auto it = map.find(word);
	return (it != map.end()) ? it->second : 0;
}

struct LineEffect {
	Effect effect = Effect::None;
	// The word that carries the sign; the other words of the same meaning only share its colour.
	int word = -1;
	std::vector<char> tinted;

	[[nodiscard]] bool has(int index) const {
		return index >= 0 && index < int(tinted.size()) && tinted[index];
	}
};

// The words go through Lyrics::NormalizedWord first; `special` names the effects that depend on the song, None for most words.
[[nodiscard]] inline LineEffect ChooseLineEffect(const QStringList &normalized, const std::vector<Effect> &special = {}) {
	// Counting to four is a rhythm, not a fact; a number of digits needs no second one above it.
	constexpr auto kFirstNumber = 5;
	static const auto answers = WordSet("вот thats");
	// WHY: "die" is an article in German songs.
	static const auto beforeDie = WordSet("to i ill id we you they will would wanna gonna gotta could can ever must should let me us just or and");
	auto effects = std::vector<Effect>(normalized.size(), Effect::None);
	auto result = LineEffect();
	for (auto i = 0; i != int(normalized.size()); ++i) {
		const auto &word = normalized[i];
		const auto previous = i ? normalized[i - 1] : QString();
		auto effect = WordEffect(word);
		if (effect == Effect::None && !word.isEmpty() && !word[0].isDigit() && NumberValue(word) >= kFirstNumber) {
			effect = Effect::Number;
		}
		// "Вот почему" gives a reason, it does not ask for one.
		if (IsNegation(previous)
			|| (effect == Effect::Ask && answers.contains(previous))
			|| (word == u"die" && !beforeDie.contains(previous))) {
			effect = Effect::None;
		}
		if (i < int(special.size()) && special[i] != Effect::None && (effect == Effect::None || special[i] < effect)) {
			effect = special[i];
		}
		effects[i] = effect;
		if (effect != Effect::None && (result.word < 0 || effect < result.effect)) {
			result.effect = effect;
			result.word = i;
		}
	}
	for (const auto effect : effects) {
		result.tinted.push_back(result.effect != Effect::None && effect == result.effect);
	}
	return result;
}

} // namespace Whitegram::Music::Words
