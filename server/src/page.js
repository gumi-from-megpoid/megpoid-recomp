/* The ranking for browsers. */
import { SONGS } from "./songs.js";

const LEVEL = ["", "Easy", "Normal", "Hard", "Expert"], GRADE = ["Perfect", "Full combo", "Excellent", "Clear", ""];
const safe = s => String(s).replace(/[&<>"']/g, c => `&#${c.charCodeAt(0)};`);
const number = n => n.toLocaleString("en-US");
const titleOf = (song, title) => SONGS[song - 1] ?? title;

const html = (title, body) => new Response(`<!DOCTYPE html>
<html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1"><title>${safe(title)}</title>
<style>
:root { color-scheme: light dark; --line: light-dark(#d9e4cc, #37402f); --soft: light-dark(#5d6c5f, #a3b09a); --link: light-dark(#1f7a12, #a8d218); }
body { font: 16px/1.5 system-ui, sans-serif; max-width: 52rem; margin: 0 auto; padding: 1rem; background: light-dark(#fbfcf7, #171b14); color: light-dark(#231815, #eef3e8); }
h1 { font-size: 1.5rem; border-bottom: 4px solid #f69e00; padding-bottom: .4rem; }
a { color: var(--link); }
.wide { overflow-x: auto; }
table { border-collapse: collapse; width: 100%; }
th { text-align: left; color: var(--soft); font-weight: 600; font-size: .85rem; }
th, td { padding: .4rem .6rem; border-bottom: 1px solid var(--line); }
.n { text-align: right; font-variant-numeric: tabular-nums; }
p { color: var(--soft); }
</style>
${body}</html>`, { headers: {
    "content-type": "text/html; charset=utf-8", "cache-control": "public, max-age=60",
    "content-security-policy": "default-src 'none'; style-src 'unsafe-inline'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'", "x-content-type-options": "nosniff" } });

export function page(charts) {
    const songs = new Map();
    for (const c of charts) { if (!songs.has(c.song)) songs.set(c.song, { title: titleOf(c.song, c.title), players: [] }); songs.get(c.song).players[c.level] = c.players; }
    const rows = [...songs].map(([song, s]) => `<tr><td>${safe(s.title)}</td>${[1, 2, 3, 4].map(l => `<td class="n">${s.players[l] ? `<a href="/?song=${song}&amp;level=${l}" aria-label="${safe(s.title)}, ${LEVEL[l]}: ${s.players[l]} players">${number(s.players[l])}</a>` : ""}</td>`).join("")}</tr>`);
    return html("Megpoid the Music# ranking", `<h1>Megpoid the Music# ranking</h1>
${rows.length ? `<p>How many players have a score in each song. Choose one to see the ranking.</p><div class="wide"><table><thead><tr><th>Song</th>${LEVEL.slice(1).map(l => `<th class="n">${l}</th>`).join("")}</tr></thead><tbody>${rows.join("")}</tbody></table></div>` : "<p>No scores yet.</p>"}`);
}

export function chartPage(song, level, t) {
    const title = `${titleOf(song, t.title) || "Song"} (${LEVEL[level]})`;
    const rows = t.rows.map((r, i) => `<tr><td class="n">${i + 1}</td><td>${safe(r.name)}</td><td class="n">${number(r.score)}</td><td class="n">${number(r.combo)}</td><td>${GRADE[r.grade]}</td><td>${new Date(r.at).toISOString().slice(0, 10)}</td></tr>`);
    return html(title, `<h1>${safe(title)}</h1><p><a href="/">All songs</a> · ${number(t.players)} player${t.players === 1 ? "" : "s"}</p>
${rows.length ? `<div class="wide"><table><thead><tr><th class="n">Rank</th><th>Player</th><th class="n">Score</th><th class="n">Combo</th><th>Result</th><th>Date</th></tr></thead><tbody>${rows.join("")}</tbody></table></div>` : "<p>No scores yet.</p>"}`);
}
