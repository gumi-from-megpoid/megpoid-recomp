-- A player is whoever has the secret their game made for them; only its hash is here.
CREATE TABLE players (
    id   INTEGER PRIMARY KEY,
    key  TEXT NOT NULL UNIQUE,
    name TEXT NOT NULL,
    at   INTEGER NOT NULL
);

-- A chart is a song in one difficulty. `players` saves counting them.
CREATE TABLE charts (
    song    INTEGER NOT NULL,
    level   INTEGER NOT NULL,
    title   TEXT NOT NULL,
    players INTEGER NOT NULL DEFAULT 0,
    PRIMARY KEY (song, level)
) WITHOUT ROWID;

-- The best of each player in each chart. `counts` are brilliant, great, good, bad and miss.
CREATE TABLE scores (
    song   INTEGER NOT NULL,
    level  INTEGER NOT NULL,
    player INTEGER NOT NULL,
    score  INTEGER NOT NULL,
    combo  INTEGER NOT NULL,
    counts TEXT NOT NULL,
    grade  INTEGER NOT NULL,
    at     INTEGER NOT NULL,
    PRIMARY KEY (player, song, level)
) WITHOUT ROWID;
CREATE INDEX ranking ON scores (song, level, score DESC, at, player);

CREATE TRIGGER score_added AFTER INSERT ON scores BEGIN
    UPDATE charts SET players = players + 1 WHERE song = new.song AND level = new.level;
END;
CREATE TRIGGER score_removed AFTER DELETE ON scores BEGIN
    UPDATE charts SET players = players - 1 WHERE song = old.song AND level = old.level;
END;
