/* Runs the Worker on this computer with an empty database and asks it things. npm test */
import assert from "node:assert/strict";
import { spawn, execFileSync } from "node:child_process";
import { mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, dirname } from "node:path";
import { fileURLToPath } from "node:url";
import { keyOf, most, mostWith } from "../src/worker.js";

process.chdir(join(dirname(fileURLToPath(import.meta.url)), ".."));
const kept = mkdtempSync(join(tmpdir(), "megpoid-scores-")), port = 18787, base = `http://127.0.0.1:${port}`;
const wrangler = "node_modules/wrangler/bin/wrangler.js", env = { ...process.env, WRANGLER_SEND_METRICS: "false", CI: "1" };
execFileSync(process.execPath, [wrangler, "d1", "migrations", "apply", "megpoid-scores", "--local", "--persist-to", kept], { env, stdio: "pipe" });
const server = spawn(process.execPath, [wrangler, "dev", "--port", port, "--ip", "127.0.0.1", "--persist-to", kept], { env, stdio: "pipe", detached: true });
let said = "";
for (const s of [server.stdout, server.stderr]) s.on("data", d => said += d);

let caller = 0;                          /* each test is another address, or the limits would stop them */
const ask = async (method, path, { key, body, from = `10.0.0.${caller}` } = {}) => {
    const r = await fetch(base + path, { method, body, headers: { "cf-connecting-ip": from, ...(key && { authorization: `Bearer ${key}` }) } });
    const t = await r.text();
    return { status: r.status, text: t, lines: t.trimEnd().split("\n").map(l => l.split("\t")) };
};
const REAL = [
    [5, 4, 109836, 235, 235, 0, 0, 0, 0],
    [5, 4, 65765, 30, 219, 0, 0, 0, 16],
    [5, 4, 61105, 15, 208, 0, 0, 0, 27],
    [5, 4, 54478, 13, 189, 0, 0, 0, 46],
    [5, 1, 30149, 105, 105, 0, 0, 0, 0],
    [5, 2, 50247, 108, 108, 0, 0, 0, 0],
    [5, 3, 79599, 168, 168, 0, 0, 0, 0],
    [16, 1, 30828, 86, 86, 0, 0, 0, 0],
    [29, 4, 109628, 322, 322, 0, 0, 0, 0],
    [20, 4, 33228, 27, 13, 38, 220, 60, 15],
    [8, 4, 99265, 292, 168, 120, 4, 0, 0],
];
const who = c => c.repeat(64);
const score = (o = {}) => { const s = { song: 1, level: 2, score: 4000, combo: 90, counts: [60, 30, 5, 3, 2], grade: 3, title: "", ...o }; return ["score", s.song, s.level, s.score, s.combo, ...s.counts, s.grade, s.title].join("\t"); };
const send = (key, name, ...scores) => ask("POST", "/v1/scores", { key, body: ["megpoid 1", `name\t${name}`, ...scores].join("\n") + "\n" });
const test = async (name, f) => { caller++; await f(); console.log("ok   " + name); };

let failed = 0;
try {
/* songs as they were really played in the game: song, level, points, combo, judgements */
    for (const [song, level, points, combo, ...counts] of REAL) {
        const top = most(song, level, counts, combo);
        assert.ok(top >= points, `${song} ${level}: ${points} of ${top}`);
        assert.ok(top < points * 1.6, `${song} ${level}: ${top} is far more than ${points}`);
    }
    assert.equal(most(5, 4, [236, 0, 0, 0, 0], 236), 0);       /* more than there is to hit */
    assert.ok(mostWith(5, 4, 235) >= 109836 && mostWith(5, 4, 235) < 113000 && mostWith(5, 4, 236) === 0);

    for (let i = 0; ; i++) { try { await fetch(base); break; } catch { if (i > 150) throw new Error("the server did not start\n" + said); await new Promise(r => setTimeout(r, 200)); } }

    await test("the first score", async () => assert.deepEqual((await send(who("a"), "Anna", score())).lines, [["ok"], ["place", "1", "2", "1", "1", "4000", "1"]]));
    await test("a better player", async () => assert.deepEqual((await send(who("b"), "ベル", score({ score: 5000 }))).lines[1], ["place", "1", "2", "1", "2", "5000", "1"]));
    await test("a lower one changes nothing", async () => assert.deepEqual((await send(who("a"), "Anna", score({ score: 3000 }))).lines[1], ["place", "1", "2", "2", "2", "4000", "0"]));
    await test("a tie is below", async () => assert.equal((await send(who("c"), "Cleo", score({ score: 5000 }))).lines[1][3], "2"));
    await test("the ranking", async () => {
        const t = await ask("GET", "/v1/top?song=1&level=2", { key: who("a") });
        assert.deepEqual(t.lines, [["ok"], ["players", "3"], ["me", "3", "4000"], ["row", "1", "5000", "90", "3", "0", "ベル"], ["row", "2", "5000", "90", "3", "0", "Cleo"], ["row", "3", "4000", "90", "3", "1", "Anna"]]);
        assert.equal((await ask("GET", "/v1/top?song=1&level=2&from=2&count=1")).lines.at(-1)[6], "Anna");
        assert.deepEqual((await ask("GET", "/v1/top?song=2&level=2")).lines, [["ok"], ["players", "0"]]);
    });
    await test("a better one moves up", async () => {
        assert.deepEqual((await send(who("a"), "Anna", score({ score: 6000 }))).lines[1], ["place", "1", "2", "1", "3", "6000", "1"]);
        assert.equal((await ask("GET", "/v1/top?song=1&level=2")).lines[1][1], "3");
    });
    await test("another name", async () => {
        assert.deepEqual((await send(who("a"), " New\u202E  <b>name</b> of Anna ")).lines, [["ok"]]);
        assert.equal((await ask("GET", "/v1/top?song=1&level=2&count=1")).lines.at(-1)[6], "New <b>name</b> o");
    });
    await test("mods by their titles", async () => {
        const title = "A mod's <i>song</i>", song = keyOf(title);
        assert.equal((await send(who("a"), "Anna", score({ song, title }))).lines[1][0], "place");
        assert.equal((await send(who("a"), "Anna", score({ song, title: "Another" }))).lines[1][0], "refused");
        assert.ok(!(await ask("GET", "/")).text.includes("A mod"));
        await send(who("b"), "Bell", score({ song, title }));
        const p = (await ask("GET", "/")).text;
        assert.ok(p.includes("A mod&#39;s &#60;i&#62;song") && !p.includes("<i>"));
    });
    await test("out of a saved game", async () => {
        const saved = o => score({ song: 9, counts: [0, 0, 0, 0, 0], grade: 4, ...o });
        assert.equal((await send(who("a"), "Anna", saved({ score: 25000 }))).lines[1][0], "place");
        assert.equal((await send(who("a"), "Anna", saved({ score: 90000 }))).lines[1][0], "refused");
        assert.equal((await send(who("a"), "Anna", saved({ combo: 0 }))).lines[1][0], "refused");
    });
    await test("what cannot be", async () => {
        for (const s of [{ song: 31 }, { song: 0 }, { level: 5 }, { score: 0 }, { score: 55000, counts: [108, 0, 0, 0, 0], combo: 108, grade: 0 }, { score: 45000 }, { counts: [109, 0, 0, 0, 0], combo: 109, grade: 0 }, { score: -5 }, { score: "1e5" }, { combo: 96 }, { grade: 0 }, { grade: 4 }, { counts: [0, 0, 0, 0, 9] },
            { counts: [1, 0, 0, 0, 99], combo: 1, score: 20000 }, { counts: [60, 30, 5, 3, 0] }]) assert.equal((await send(who("d"), "Dora", score(s))).lines[1][0], "refused", JSON.stringify(s));
        assert.equal((await ask("GET", "/v1/top?song=1&level=2")).lines[1][1], "3");
    });
    await test("real plays", async () => {
        for (const [song, level, points, combo, ...counts] of REAL) {
            const grade = counts[4] ? 3 : counts[3] ? 1 : 0;
            assert.equal((await send(who("9"), "Hana", score({ song, level, score: points, combo, counts, grade }))).lines[1][0], "place", `${song} ${level} ${points}`);
        }
    });
    await test("what is not understood", async () => {
        assert.equal((await send("short", "Eve", score())).status, 401);
        assert.equal((await ask("POST", "/v1/scores", { key: who("e"), body: "hello" })).status, 400);
        assert.equal((await send(who("e"), "\u200B", score())).status, 400);
        assert.equal((await ask("POST", "/v1/scores", { key: who("e"), body: "x".repeat(20000) })).status, 413);
        assert.equal((await ask("GET", "/v1/top?song=1&level=2&count=51")).status, 400);
        assert.equal((await ask("GET", "/v1/top?song=1';--&level=2")).status, 400);
        assert.equal((await ask("PUT", "/v1/scores")).status, 404);
    });
    await test("the pages", async () => {
        const p = await ask("GET", "/?song=1&level=2");
        assert.equal(p.status, 200);
        assert.ok(p.text.includes("6,000") && p.text.includes("Bell"));
    });
    await test("both at once", async () => {
        const all = await Promise.all([1, 2, 3, 4, 5].map(n => send(who("f"), "Fay", score({ song: 3, score: n * 1000 }))));
        assert.ok(all.every(a => a.status === 200));
        assert.deepEqual((await ask("GET", "/v1/top?song=3&level=2")).lines.slice(1), [["players", "1"], ["row", "1", "5000", "90", "3", "0", "Fay"]]);
    });
    await test("forgetting a player", async () => {
        assert.equal((await ask("DELETE", "/v1/player", { key: who("a") })).text, "ok\n");
        const t = await ask("GET", "/v1/top?song=1&level=2", { key: who("a") });
        assert.equal(t.lines[1][1], "2");
        assert.ok(!t.lines.some(l => l[0] === "me"));
    });
    await test("too many requests", async () => {
        const all = await Promise.all(Array.from({ length: 40 }, () => send(who("g"), "Gil")));
        assert.ok(all.some(a => a.status === 429), "no limit");
    });
} catch (e) { failed = 1; console.error(e); console.error(said.slice(-3000)); }
process.kill(-server.pid);
rmSync(kept, { recursive: true, force: true });
process.exit(failed);
