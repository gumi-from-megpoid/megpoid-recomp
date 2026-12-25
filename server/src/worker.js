/* The online ranking of Megpoid the Music#: a Cloudflare Worker with a D1 database. README.md says how to run one.
 *
 *   POST   /v1/scores   the player's name and their scores         <- src/host/scores.c
 *   GET    /v1/top      a chart's ranking, and the player's place  <- src/host/ranks.c
 *   DELETE /v1/player   forgets the player and all their scores
 *   GET    /            the ranking as a page for browsers
 *
 * Requests and answers are lines of text with tabs between their fields, which a game in C reads easily. A player is
 * known by "Authorization: Bearer <64 hex digits>", which their game has made up; the hash of that is what is kept. */
import { CHARTS } from "./charts.js";
import { page, chartPage } from "./page.js";

const LEVELS = 4, OWN_SONGS = 30, MOST_LINES = 40, MOST_BODY = 16384, MOST_CHARTS = 1200, NAME = 17, TITLE = 120, ROWS = 50;
const MOST_NOTES = 5000;
/* The game's own rule. Each difficulty has its points: 60 % are shared among the judgements, 40 % among the combos.
 * A judgement has 4, 3, 2, 1 or 0 parts, for brilliant to miss. A held note is judged twice, at its beginning and its end (once if
 * the beginning was missed), but takes the parts of three. Two notes that come together, both brilliant or great, count double: up to
 * 8 parts more. Tapping while a note is held adds a little, too. So a perfect play has more than the difficulty's points.
 * The nth hit in a row has n - 1 parts of the combos'. */
const POINTS = [30000, 50000, 70000, 100000], FOR_NOTES = 0.6, FOR_COMBO = 0.4, SLACK = 20;
/* Of a mod's song the chart is not known: any note may come together with another, or be held, for up to ten seconds. */
const HELD_AT_MOST = 66;

/* The most a player can have with these, or 0 if the song cannot give these judgements. */
export function most(song, level, [brilliant, great, good, fine, miss], combo) {
    const all = brilliant + great + good + fine + miss, hit = brilliant + great + good, fit = brilliant + great;
    const [notes, held, together, holding] = CHARTS[song - 1]?.[level - 1] ?? [all, 0, all, HELD_AT_MOST * all];
    const judged = notes + held;
    if (all > judged || combo > judged) return 0;
    const parts = 4 * brilliant + 3 * great + 2 * good + fine + 8 * Math.min(together, fit) + holding;
    const combos = judged > 1 ? Math.min(1, hit * Math.max(0, combo - 1) / (judged * (judged - 1))) : 0;
    return POINTS[level - 1] * (FOR_NOTES * parts / (4 * (judged + held)) + FOR_COMBO * combos) + SLACK;
}
/* The same for a best out of a saved game, of which only the combo is known. */
export function mostWith(song, level, combo) {
    const chart = CHARTS[song - 1]?.[level - 1], judged = chart ? chart[0] + chart[1] : Math.max(combo, 1);
    return combo > judged ? 0 : most(song, level, [judged, 0, 0, 0, 0], combo);
}
const GRADES = 4;                       /* 0 all brilliant to good .. 3 cleared, 4 not known; what is not cleared has no score here */

class Refused extends Error { constructor(status, text) { super(text); this.status = status; } }

const text = (lines, status = 200) => new Response(lines.join("\n") + "\n", {
    status, headers: { "content-type": "text/plain; charset=utf-8", "cache-control": "no-store" } });

/* A whole number as it is written, or null: no signs, spaces or fractions. */
const whole = s => /^\d{1,10}$/.test(s ?? "") ? Number(s) : null;
/* One line, without what cannot be seen or turns the writing around. */
const clean = (s, most) => [...(s ?? "").normalize("NFC").replace(/[\p{C}\p{Zl}\p{Zp}]/gu, "").replace(/\s+/gu, " ").trim()].slice(0, most).join("").trim();

/* A mod's song is known by its title: match_key in src/host/match.c. */
export function keyOf(title) {
    let h = 0x811C9DC5;
    for (const b of new TextEncoder().encode(title)) h = Math.imul(h ^ b, 0x01000193);
    return (h | 0x80000000) >>> 0;
}

const isSong = n => n !== null && ((n >= 1 && n <= OWN_SONGS) || (n >= 0x80000000 && n <= 0xFFFFFFFF));
const isLevel = n => n !== null && n >= 1 && n <= LEVELS;

/* score, song, level, points, combo, five counts, grade, title */
function readScore(f) {
    const [song, level, score, combo] = f.slice(1, 5).map(whole), counts = f.slice(5, 10).map(whole), grade = whole(f[10]), title = f[11] ?? "";
    if (f.length !== 12 || !isSong(song) || !isLevel(level) || score === null || combo === null || grade === null || counts.includes(null)) return null;
    if (song > OWN_SONGS && (keyOf(title) !== song || clean(title, TITLE) !== title)) return null;
    const best = { song, level, score, combo, counts: counts.join(" "), grade, title: song > OWN_SONGS ? title : "" };
    /* Out of a saved game, which keeps the points and the combo only. */
    if (grade === GRADES) return score >= 1 && combo >= 1 && combo <= MOST_NOTES && score <= mostWith(song, level, combo) && counts.every(n => !n) ? best : null;
    const notes = counts.reduce((a, b) => a + b), hit = counts[0] + counts[1] + counts[2];
    if (score < 1 || notes < 1 || notes > MOST_NOTES || combo > hit || !hit || grade > GRADES) return null;
    /* The game's own rule: 0 is without a bad or a miss, 1 without a miss, 2 and 3 with misses. */
    if (grade !== (counts[4] ? (grade === 2 ? 2 : 3) : counts[3] ? 1 : 0)) return null;
    return score > most(song, level, counts, combo) ? null : best;
}

async function keyFrom(request) {
    const m = /^Bearer ([0-9a-f]{64})$/.exec(request.headers.get("authorization") ?? "");
    if (!m) return null;
    const hash = new Uint8Array(await crypto.subtle.digest("SHA-256", new TextEncoder().encode(m[1])));
    return [...hash].map(b => b.toString(16).padStart(2, "0")).join("");
}

/* Of two who have the same, the one who had it first is above. */
const above = (db, s) => db.prepare("SELECT COUNT(*) AS n FROM scores WHERE song = ?1 AND level = ?2 AND (score > ?3 OR (score = ?3 AND (at < ?4 OR (at = ?4 AND player < ?5))))")
    .bind(s.song, s.level, s.score, s.at, s.player);

async function addScores(request, db) {
    const key = await keyFrom(request);
    if (!key) throw new Refused(401, "no player");
    if (Number(request.headers.get("content-length") ?? 0) > MOST_BODY) throw new Refused(413, "too long");
    const body = await request.text();
    if (body.length > MOST_BODY) throw new Refused(413, "too long");
    const lines = body.split("\n").filter(l => l).map(l => l.split("\t"));
    if (lines.length > MOST_LINES || lines.shift()?.[0] !== "megpoid 1") throw new Refused(400, "not understood");

    let name = "";
    const best = new Map(), answer = [];
    for (const f of lines) {
        if (f[0] === "name") { name = clean(f[1], NAME); continue; }
        if (f[0] !== "score") throw new Refused(400, "not understood");
        const s = readScore(f), at = `${f[1]} ${f[2]}`;
        if (!s) { answer.push(["refused", whole(f[1]) ?? 0, whole(f[2]) ?? 0].join("\t")); continue; }
        if (!(best.get(at)?.score >= s.score)) best.set(at, s);
    }
    if (!name) throw new Refused(400, "no name");

    const now = Date.now();
    let player = await db.prepare("SELECT id, name FROM players WHERE key = ?").bind(key).first();
    if (!player) {
        if (!best.size) return text(["ok", ...answer]);           /* a name alone makes nobody a player */
        await db.prepare("INSERT INTO players (key, name, at) VALUES (?, ?, ?) ON CONFLICT (key) DO NOTHING").bind(key, name, now).run();
        player = await db.prepare("SELECT id, name FROM players WHERE key = ?").bind(key).first();
    }
    if (player.name !== name) await db.prepare("UPDATE players SET name = ? WHERE id = ?").bind(name, player.id).run();
    if (!best.size) return text(["ok", ...answer]);

    const list = [...best.values()].map(s => ({ ...s, player: player.id, at: now }));
    const had = await db.batch(list.map(s => db.prepare("SELECT score, at FROM scores WHERE player = ? AND song = ? AND level = ?").bind(s.player, s.song, s.level)));
    const better = list.filter((s, i) => !(had[i].results[0]?.score >= s.score));
    if (better.some((s, i) => s.song > OWN_SONGS)) {
        const { n } = await db.prepare("SELECT COUNT(*) AS n FROM scores WHERE player = ?").bind(player.id).first();
        if (n + better.length > MOST_CHARTS) throw new Refused(403, "too many songs");
    }
    if (better.length) await db.batch(better.flatMap(s => [
        db.prepare("INSERT INTO charts (song, level, title) VALUES (?, ?, ?) ON CONFLICT DO NOTHING").bind(s.song, s.level, s.title),
        db.prepare("INSERT INTO scores (song, level, player, score, combo, counts, grade, at) VALUES (?, ?, ?, ?, ?, ?, ?, ?) " +
            "ON CONFLICT DO UPDATE SET score = excluded.score, combo = excluded.combo, counts = excluded.counts, grade = excluded.grade, at = excluded.at WHERE excluded.score > scores.score")
            .bind(s.song, s.level, s.player, s.score, s.combo, s.counts, s.grade, s.at) ]));

    const stand = list.map((s, i) => better.includes(s) ? s : { ...s, score: had[i].results[0].score, at: had[i].results[0].at });
    const places = await db.batch(stand.flatMap(s => [above(db, s), db.prepare("SELECT players FROM charts WHERE song = ? AND level = ?").bind(s.song, s.level)]));
    stand.forEach((s, i) => answer.push(["place", s.song, s.level, places[i * 2].results[0].n + 1, places[i * 2 + 1].results[0]?.players ?? 1, s.score, better.includes(list[i]) ? 1 : 0].join("\t")));
    return text(["ok", ...answer]);
}

async function readTop(db, song, level, from, count) {
    const [chart, rows] = await db.batch([
        db.prepare("SELECT players, title FROM charts WHERE song = ? AND level = ?").bind(song, level),
        db.prepare("SELECT s.player, p.name, s.score, s.combo, s.counts, s.grade, s.at FROM scores s JOIN players p ON p.id = s.player " +
            "WHERE s.song = ? AND s.level = ? ORDER BY s.score DESC, s.at, s.player LIMIT ? OFFSET ?").bind(song, level, count, from) ]);
    return { players: chart.results[0]?.players ?? 0, title: chart.results[0]?.title ?? "", rows: rows.results };
}

async function top(request, url, db) {
    const q = url.searchParams, song = whole(q.get("song")), level = whole(q.get("level")), from = whole(q.get("from") ?? "0"), count = whole(q.get("count") ?? "20");
    if (!isSong(song) || !isLevel(level) || from === null || from > 10000 || !count || count > ROWS) throw new Refused(400, "not understood");
    const key = await keyFrom(request), t = await readTop(db, song, level, from, count);
    const mine = key && await db.prepare("SELECT s.song, s.level, s.player, s.score, s.at FROM players p JOIN scores s ON s.player = p.id WHERE p.key = ? AND s.song = ? AND s.level = ?").bind(key, song, level).first();
    const lines = ["ok", `players\t${t.players}`];
    if (mine) lines.push(`me\t${(await above(db, mine).first()).n + 1}\t${mine.score}`);
    t.rows.forEach((r, i) => lines.push(["row", from + i + 1, r.score, r.combo, r.grade, r.player === mine?.player ? 1 : 0, r.name].join("\t")));
    return text(lines);
}

async function forget(request, db) {
    const key = await keyFrom(request);
    if (!key) throw new Refused(401, "no player");
    const player = await db.prepare("SELECT id FROM players WHERE key = ?").bind(key).first();
    if (player) await db.batch([db.prepare("DELETE FROM scores WHERE player = ?").bind(player.id), db.prepare("DELETE FROM players WHERE id = ?").bind(player.id)]);
    return text(["ok"]);
}

async function answer(request, env) {
    const url = new URL(request.url), what = `${request.method} ${url.pathname}`;
    const writes = request.method !== "GET", limit = writes ? env.WRITES : env.READS;
    if (limit && !(await limit.limit({ key: request.headers.get("cf-connecting-ip") ?? "" })).success) throw new Refused(429, "too many requests");
    switch (what) {
    case "POST /v1/scores": return addScores(request, env.DB);
    case "GET /v1/top": return top(request, url, env.DB);
    case "DELETE /v1/player": return forget(request, env.DB);
    case "GET /": {
        const song = whole(url.searchParams.get("song")), level = whole(url.searchParams.get("level"));
        if (isSong(song) && isLevel(level)) return chartPage(song, level, await readTop(env.DB, song, level, 0, ROWS));
        /* A mod's song is shown once a second player has it, so that nobody writes on the page all by themselves. */
        return page((await env.DB.prepare("SELECT song, level, title, players FROM charts WHERE players > 0 AND (song <= ? OR players > 1) ORDER BY song, level LIMIT 1000").bind(OWN_SONGS).all()).results);
    }
    default: throw new Refused(404, "nothing here");
    }
}

export default {
    async fetch(request, env) {
        try { return await answer(request, env); }
        catch (e) {
            if (e instanceof Refused) return text([e.message], e.status);
            console.error(e);
            return text(["the server failed"], 500);
        }
    }
};
