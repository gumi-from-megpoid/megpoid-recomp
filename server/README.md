# The online ranking's server

A Cloudflare Worker with a D1 database. It keeps every player's best score for each song and difficulty, and hands out the ranking to the game and as a web page. It is made to fit the free plan.

## Setting it up

You need a Cloudflare account and Node.js.

1. In this folder: `npm install`
2. `npx wrangler login`
3. `npx wrangler d1 create megpoid-scores` prints a `database_id`. Put it into `wrangler.jsonc`, in place of the zeros. If wrangler offers to change the file itself, say no: the binding has to stay named `DB`.
4. `npm run deploy` makes the tables and puts the Worker online. It prints the address, such as `https://megpoid-scores.<you>.workers.dev`. Open it in a browser: an empty ranking should show.
5. Put that address into `src/host/scores_server.h` and build the game and its installers. Every copy then uses your server.

Without step 5, players can enter the address themselves under *Settings > General > Ranking server*. That setting also wins over the built-in address.

After a change to the server, `npm run deploy` again. It keeps the scores.

## Trying it on your computer

`npm run dev` runs it on `http://localhost:8787` with a database of its own. Start the game with `MEGPOID_SCORES=http://localhost:8787`. Plain `http` is accepted only for `localhost` and `127.0.0.1`. `npm test` runs the tests.

## What the free plan allows

On the free plan, Workers answers 100,000 requests a day, and D1 reads 5 million rows and writes 100,000 rows a day and stores 5 GB in all. Cloudflare can change these, so look at their pricing pages. When a day's limit is reached, requests fail until midnight UTC. The game then says that it cannot reach the ranking, keeps unsent scores and tries again later. Nothing is charged.

`wrangler.jsonc` also limits each address to 120 reads and 20 uploads a minute.

## Cheating

The server refuses scores that cannot come out of the game's scoring: more points than the judgements and combo can give in that song, more judgements than it has notes, or a song that was failed. How many notes each of the game's songs has is in `src/charts.js`, and the rule is `most()` in `src/worker.js`. For songs from mods, whose notes the server does not know, the limit is loose. Scores are still counted on the player's own device, so someone determined can send a made-up one that is possible. Bests from an older saved game come with points and combo only, and are checked against the most that combo can give.

To remove a player, find their number, then delete their scores and them:

```sh
npx wrangler d1 execute megpoid-scores --remote --command "SELECT id, name FROM players WHERE name LIKE '%name%'"
npx wrangler d1 execute megpoid-scores --remote --command "DELETE FROM scores WHERE player = 123; DELETE FROM players WHERE id = 123"
```

## What it stores

A player's name, the hash of a secret their game made up, and for each chart the score, combo, judgements, grade and time. No addresses, accounts or e-mail. Uploading is off until the player agrees, and *Online Ranking > Options* in the game deletes everything of theirs.

## Songs from mods

They are told apart by their title, so everyone with a song of the same title shares one ranking. Songs of the game whose notes a mod changes are not sent.
