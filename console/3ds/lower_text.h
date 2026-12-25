/* What the lower screen says, in Japanese and in English. console/tools/lower_art.c reads this file too: every letter in
 * it gets drawn. */
#ifndef MEGPOID_LOWER_TEXT_H
#define MEGPOID_LOWER_TEXT_H

typedef struct { const char *ja, *en; } both;

/* The game's own songs in English, by their numbers; the game's table has their names in Japanese. */
typedef struct { const char *title, *artist; } song_name;
static const song_name SONG_EN[31] = {
    [1] = { "Forever Like This", "rerulili" },
    [2] = { "It's Raining.", "rerulili" },
    [3] = { "raid of glass", "maya" },
    [4] = { "Rosetta", "Tooka-P" },
    [5] = { "Love Will Surely Soar☆", "Noboru↑" },
    [6] = { "Life Reset Button", "kemu" },
    [7] = { "Requiem", "Peperon Nijihara" },
    [8] = { "The Color of the Next Blossom", "Takanon" },
    [9] = { "The Trumpet-Playing Boy", "PIROPARU" },
    [10] = { "A Kappa Is Boiling Slugs in My Kitchen", "Manbou-P" },
    [11] = { "VERSUS", "Umetora" },
    [12] = { "Ten-Faced", "YM" },
    [13] = { "I Want to Meet You", "Dios/Signal-P" },
    [14] = { "Sky-Colored Eyes", "Aruka-P" },
    [15] = { "Carnival", "otetsu" },
    [16] = { "blue bird", "Toku-P Feat. Megpoid" },
    [17] = { "KiLLER LADY", "Hachioji-P" },
    [18] = { "Holography", "Darvish-P × Silent Symphonia" },
    [19] = { "Festival Music", "buzzG" },
    [20] = { "Mozaik Role", "DECO*27" },
    [21] = { "Cutoff Line", "40mP" },
    [22] = { "Amanojaku", "164" },
    [23] = { "Dystopia Zipangu", "cosMo@Bousou-P" },
    [24] = { "Cattleya", "Niina Aota a.k.a Yuzuhiko" },
    [25] = { "EAT ME", "OSTER project" },
    [26] = { "Happy × Shiny", "Binio" },
    [27] = { "Singing Cavaliere", "Maiden Knight" },
    [28] = { "Megu Megu☆Fire Endless Night", "samfree" },
    [29] = { "Sleep, Sky, Walk", "Yuuyu" },
    [30] = { "Electric Star feat. GUMI", "Hachioji-P" },
};

static const both T_MENU = { "メニュー", "Menu" }, T_TOUCH = { "タッチで選んでね", "Touch to choose" },
    T_SONGS = { "リズムゲーム", "Rhythm Game" }, T_PLAY = { "あそぶ", "Play" }, T_BACK = { "もどる", "Back" }, T_CHANGE = { "変更", "Change" },
    T_SCORE = { "スコア", "Score" }, T_COMBO = { "コンボ", "Combo" }, T_BEST = { "ベストスコア", "Best score" }, T_BEST_COMBO = { "ベストコンボ", "Best combo" },
    T_PLAYS = { "プレイ", "Plays" }, T_CLEAR = { "クリア", "Clear" }, T_UNPLAYED = { "まだあそんでいません", "Not played yet" }, T_UNCLEARED = { "まだクリアしていません", "Not cleared yet" },
    T_LOCKED = { "まだ持っていない曲です", "You do not have this song yet" }, T_SHOP = { "ショップをのぞいてみよう", "Have a look in the shop" },
    T_CLEARED = { "クリアした曲", "Songs cleared" }, T_OWNED = { "持っている曲", "Songs you have" },
    T_READY = { "準備はいい？", "Get ready!" }, T_LOADING = { "読みこみ中…", "Loading..." },
    T_LIFE = { "グルーヴ", "Groove" }, T_RESULT = { "リザルト", "Result" }, T_NEXT = { "つぎへ", "Next" }, T_FAILED = { "ざんねん…", "Too bad..." },
    T_PAUSE = { "ポーズ", "Pause" }, T_OK = { "決定", "OK" }, T_NEW_BEST = { "ベスト更新！", "New best!" },
    T_START = { "スタート", "Start" }, T_START_HINT = { "画面をタッチしてスタート", "Touch the screen to start" }, T_START_KEY = { "START", "START" },
    T_SELECT_KEY = { "SELECT", "SELECT" }, T_STAR = { "レベル", "Level" }, T_MOVE = { "えらぶ", "Move" }, T_BPM = { "テンポ", "Tempo" }, T_NOTES = { "ノーツ", "notes" },
    T_LANGUAGE = { "English", "日本語" };         /* the one to change to */

/* The menus of heart buttons, by their page's number and in the order of the game's lists. The main menu's own begins
 * with an empty row, which is left out; the others go round. */
static const struct { int page, items, round; both name, item[7]; } HEARTS[] = {
    { 200, 7, 0, { "メニュー", "Menu" }, { { "チュートリアル", "Tutorial" }, { "通信協力プレイ", "Online Co-op" }, { "リズムゲーム", "Rhythm Game" },
        { "GUMIルーム", "GUMI's Room" }, { "ショップ", "Shop" }, { "マイデータ", "My Data" }, { "その他", "Other" } } },
    { 300, 4, 1, { "マイデータ", "My Data" }, { { "マイプロフィール", "My Profile" }, { "総プレイ情報", "Play Totals" }, { "各楽曲プレイ情報", "Song Records" }, { "通信協力プレイログ", "Co-op Log" } } },
    { 400, 7, 1, { "GUMIルーム", "GUMI's Room" }, { { "日記", "Diary" }, { "プレゼント", "Presents" }, { "衣装変更", "Outfits" }, { "GUMIとお話し", "Talk to GUMI" },
        { "模様替え", "Redecorate" }, { "ギャラリー", "Gallery" }, { "プレイヤー", "Player" } } },
    { 600, 5, 1, { "ショップ", "Shop" }, { { "衣装", "Outfits" }, { "ルームコンセプト", "Room Concepts" }, { "ルームアイテム", "Room Items" }, { "リズムアイテム", "Rhythm Items" }, { "プレゼント", "Presents" } } },
};

static const both LEVEL_NAME[4] = { { "EASY", "EASY" }, { "NORMAL", "NORMAL" }, { "CHALLENGE", "CHALLENGE" }, { "EXPERT", "EXPERT" } };

/* While a song loads. */
static const both TIP[] = {
    { "下の画面のボタンはタッチでもたたけるよ。", "The buttons down here can be played by touch as well." },
    { "長いバーは、終わりまで押しつづけよう。", "Hold a long bar until its end." },
    { "グルーヴがなくなると、曲はそこで終わり。", "When the groove runs out, so does the song." },
    { "矢印は十字ボタンでもスライドパッドでも。", "Arrows: the +Control Pad or the Circle Pad." },
    { "ショップで新しい曲や衣装が手に入るよ。", "New songs and outfits are in the shop." },
};

/* The other pages, by the first two digits of their four. */
static const struct { int from, to; both name; } PAGE_NAME[] = {
    { 110, 110, { "エラー", "Error" } }, { 100, 199, { "Megpoid the Music♯", "Megpoid the Music♯" } }, { 200, 299, { "メニュー", "Menu" } }, { 300, 399, { "マイデータ", "My Data" } }, { 400, 499, { "GUMIルーム", "GUMI's Room" } },
    { 532, 533, { "アイテム", "Items" } }, { 540, 569, { "通信協力プレイ", "Online Co-op" } }, { 500, 599, { "リズムゲーム", "Rhythm Game" } }, { 600, 699, { "ショップ", "Shop" } }, { 700, 799, { "オプション", "Options" } },
    { 800, 899, { "セーブ／ロード", "Save / Load" } }, { 900, 999, { "きせかえ", "Outfits" } }, { 1000, 1099, { "プレゼント", "Presents" } }, { 1100, 1199, { "おしゃべり", "Talk" } },
    { 1200, 1299, { "もようがえ", "Redecorate" } }, { 1300, 1399, { "ダイアリー", "Diary" } }, { 1400, 1499, { "ギャラリー", "Gallery" } }, { 1500, 1599, { "PV", "Videos" } },
    { 1700, 1799, { "フレンド", "Friends" } }, { 2000, 2099, { "称号", "Title" } }, { 2100, 2199, { "チュートリアル", "Tutorial" } }, { 2300, 9999, { "お知らせ", "Notice" } } };
#endif
