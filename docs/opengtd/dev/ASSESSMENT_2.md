# OpenGTD self-assessment, round 2 (2027-01-02)

This is the second review of OpenGTD as a game, after the round-1 work (decisions 71-83). It covers
`main` at `a789e5c` (game rules merged at `aefacad`, simulation realism at `a789e5c`), built
RelWithDebInfo on macOS and played headlessly. No game code was changed. Evidence is file:line,
numbers from runs (logs in `run/tests/`, gitignored) or screenshots in
`docs/opengtd/img/assessment_2/`. Each verdict says whether it was **observed in play (P)** or
taken **from the code or DECISIONS (C)**.

## Runs made for this review

| Run | What | Key numbers |
|---|---|---|
| `long50` | `tools/balance.sh long50 1950 4242 40 auto` | Healthy to 1965: 100 % reliability, £4.5M cash in 1964. Peak 268 MW on 200 MW standard trunks in 1966: 100 trips, opposition 1000 (100 %). **Licence revoked (unreliable) in early 1967 with £2.5M cash** (`date=718432`). |
| `long90` | `tools/balance.sh long90 1990 4242 35 auto` | Firm capacity frozen at 250 MW from 2000, opposition 1000 from 2004, **201 expansions refused ("not connected") against 5 OK**. Cash peaks at £16.0M (2005), then regulator fines of about £2M a year plus penalties of £1-3M a year. **Licence revoked (insolvent) in 2020** (`date=737881`). |
| `passive50` | `BALANCE_PLAY=0 tools/balance.sh passive50 1950 4242 20 auto` | Reliability 97 % to 73 %, towns shrink in some years (growth -716 in 1956). **Licence revoked (unreliable) in 1960**, money -£1.02M. |
| `a2020` | `tools/balance.sh a2020 2020 4242 15 auto` | Reliability 99.7-100 % every year. **Net cash -£1.375M after 15 years** (money £235k, loan £1.61M). The regulator fines it in 12 of 15 years, **£1.12M in total** (£1.09M net of bonuses). 4 builds in 15 years. |
| `a2_t100/200/300` | `tests/headless/rules_tariff*` (econ set-up at Low, 1950-52) | Profit in 1951 after £40k interest: **100 %: £18,778; 200 %: £59,099; 300 %: £13,433**. Town at the end: 100 %: 668 inhabitants, 19 houses, opposition 42.7 %; 200 %: 340, 13 houses, 78.3 % (refusing); 300 %: 491, 13 houses, 100 %. |
| `a2_tutplay` | First tutorial, `gtd_tutorial_autoplay`, 12 months with `gtd_report` | 3 forced outages in the year. Each gives 62-101 blackout hours (reliability 90-93 %), and opposition jumps from 11 % to 40-52 %, then falls back the next month. Population 559 to 489. |
| `a2_licence` | `rules_unreliable` set-up (demand x4) with screenshots | Warned at 6 strikes, revoked at 12 (January 1951). End screen: see `licence_revoked_end_screen.png`. |
| `a2_menu`, `a2_toolbar`, `a2_town`, `a2_weak`, `a2_plants`, `a2_lines` | Screenshots at 1280x720 (`-v null:ticks=N,blit`) | See the table below. |

Timescale as in round 1: about 12 real minutes per game year at 1x.

Screenshots (palette PNG, all under 150 KB):

| File | Shows |
|---|---|
| `img/assessment_2/main_menu.png` | OpenGTD logo and grid title game (good); "missing 143 sprites" warning; Play Heightmap, Highscore Table and Scenario Editor still there |
| `img/assessment_2/tutorial_overview_fined.png` | First tutorial after 1 month: "Regulator: **fined**", reliability 92.6 %, opposition 40 %; KPI lines above a scrolling text wall; tariff "per 100 MWh" |
| `img/assessment_2/town_window.png` | Town window without Passengers/Mail (good), but the *Cargo Graph* button remains; "62 blackout hours" in the tutorial's first month |
| `img/assessment_2/weak_region_news.png` | Weak region after 3 months: throttled monthly fault reports and reliability alerts with a reason (good); 600 collapses a month; "damping 100 % UNSTABLE"; "Grain production ... increases 20 %!" |
| `img/assessment_2/plant_picker_2020.png` | Plant picker unchanged: no running cost, "£1,125 k" next to "£600,000" |
| `img/assessment_2/pylons_normal.png` | New pylons and three-phase wires at normal zoom: line classes are readable |
| `img/assessment_2/pylons_closeup.png` | 400 kV double-circuit tower and substation gantry (good); status bar **£2,305,843,009,213,203,946** after `gtd_linescene` |
| `img/assessment_2/licence_revoked_end_screen.png` | Licence revoked in January 1951, shown as OpenTTD's newspaper: "Wranville Power achieves 'Businessperson' status!", "Tycoon of the Century", a steam train, dated **31 December 2050** |

---

## 1. Scorecard

| Area | Round 1 | Round 2 | Justification |
|---|---:|---:|---|
| **Fun and pacing** | 4 | **5** | There are stakes now: units fail, so reserve matters (N-1 keeps `a2020` at 99.7-100 %), the licence can be lost, and towns shrink. But decisions are still rare: `a2020` has 4 builds in 15 game years (about one every 45 real minutes), and nothing else happens (no requests or events). The long game has become a death spiral, not a sandbox. In `long90`, a company with £16M cash is refused 201 expansions by 100 % town opposition and slowly goes insolvent. In `long50` the licence is lost a year after the trunks overload. The tariff decision collapses to "set it to the cap" (3.1x profit). |
| **Onboarding** | 6 | **5** | Still no Tutorials entry on the main menu (`intro_gui.cpp`), and tutorial 1 is done within about a month. New: random forced outages hit the tutorial's single map station. The first month shows "Regulator: fined", 62 blackout hours and 40 % opposition (`tutorial_overview_fined.png`). There are 3 outages a year with opposition spiking to 52 %, near the 60 % refusal line. Outages and reserve are never taught. The first screen shows a "missing 143 sprites" warning. |
| **Realism of the power system** | 5 | **7** | Forced outages with per-technology rates and repair times, planned maintenance in the low season, unit trips as swing disturbances, AGC for the ramp (only a quarter as a step), I²R losses, and 33/132/400 kV classes with real cost and capacity ratios (DECISIONS 82-83; the overview shows "Line losses last month: 5 MWh (0.2 %)"). Remaining gaps: no voltage or reactive power, no regulator reserve check, efficiency by the current year (`grid_economy.cpp:161`), a whole town on one bus, and no transformer cost between classes. |
| **Economy and balance** | 5 | **5** | The round-1 exploits are closed: takeover price, import scarcity price and capacity fee, 300 % tariff now worse than 100 %. New imbalances: (a) the price cap is the best tariff, 3.1x profit for a grid that never expands; (b) on combined `main`, the regulator fines a 100 %-reliability 2020 grid £1.12M over 15 years, about 80 % of its -£1.375M net cash; (c) the long games end in insolvency because opposition never decays. BALANCE.md's round-2 table was measured on the realism branch *without* the game rules (`f500d00403` is not an ancestor of `aefacad0d7`), so no published table shows the economy as shipped. |
| **Visuals** | 4 | **6** | Distinct pylons (wood pole, single and double circuit lattice), three-phase sagging conductors, gantries and sealing ends (`pylons_*.png`); the OpenGTD logo and title game (`main_menu.png`). Still: a text-only plant picker and a text-wall overview, the end screen with a steam train, and the "missing sprites" warning. |
| **UI and OpenTTD leftovers** | 4 | **6** | Fixed: toolbar gaps, hidden transport settings, subsidies, company names ("Wranville Power"), survey, version string. Remaining: the *Cargo Graph* button, Play Heightmap / Highscore / Scenario Editor, farm production news ("Grain production ... increases 20 %!"), tariff "per 100 MWh", the game-over newspaper, and test money overflowing the status bar (`pylons_closeup.png`). |
| **Feedback (news, windows, overlays, sound)** | 5 | **6** | Fault reports are throttled, with alerts that carry a cause (frequency events / trips / neither = shortage), storms only over your spans, KPI lines in the overview, stranded-plant marks, and news sounds (DECISIONS 73). But the price-cap news fires every month above the cap, unthrottled (`grid_regulator.cpp:300-304`, code only). "Public opposition in X is too high" (`english.txt:6168`) names neither the cause nor the way out (cables are allowed, MANUAL l.111). Opposition causes jump month by month. "Damping 100 % UNSTABLE" contradicts itself. The licence loss is presented as a success. |
| **Stability and robustness** | 7 | **7** | No crash or hang in about 125 game years of headless play (rc=0 in every run). A failure state exists. Test money is only partly capped: `grid_linetype_console.cpp:578` and `grid_regress_console.cpp:474,555` still set `INT64_MAX / 4`. The balance matrix needs a rerun on combined `main`. |

Overall: round 1 turned a simulation into something that can be lost, and the grid now looks
like a grid. The design is now limited by **what the player is asked to decide**, and by rules
that punish success: bigger grids mean more opposition, which never decays, so a large grid
locks and dies.

---

## 2. Round-1 items: verification

| # | Item | Verdict | Evidence |
|---|---|---|---|
| 1 | Failure state | **Partly** | Works: P `passive50` revoked 1960, `long50` 1967, `long90` 2020 (insolvent), `a2_licence` January 1951. The end screen is OpenTTD's "Businessperson / Tycoon of the Century" newspaper dated 2050 (P `licence_revoked_end_screen.png`). |
| 2 | Stranded plants | **Fixed** | P: `stranded_mw=0` in every run; `long90` refuses to build rather than strand (201 "not connected"). C decision 81: window, probe and overview show it. |
| 3 | Tariff without demand response | **Partly** | P: 300 % is now worse than 100 % (£13.4k vs £18.8k), but 200 % (the 1950 cap) makes £59.1k, 3.1x. The cost is town growth (13 vs 19 houses) and 78 % opposition, which matters only to a player who will expand there. |
| 4 | Forced outages, reserve, N-1 | **Mostly** | P: `unit_trips` 3 per year in the tutorial; N-1 keeps `a2020` at 100 %. C: maintenance scheduling. Missing: a regulator reserve check and an N-1 hint in the overview (decision 82, "not done"). |
| 5 | Mid-game requests and events | **Not** | C: no event module in `src/grid/`; the news types are faults, weather, alerts and the regulator. |
| 6 | Line losses | **Fixed** | P: overview "Line losses last month: 5 MWh (0.2 %)"; C decision 83. |
| 7 | Line types as voltage classes | **Fixed** (no transformer cost) | C decision 83 (cost 0.4x / 1x / 4x, 50 / 200 / 1,500 MW); P dropdown "Standard line (132 kV)". |
| 8 | Free takeover | **Fixed** | C decision 76 (£750k at Low for a new 40 MW station); not played here. |
| 9 | Import money machine | **Fixed** | C decision 79 (`rules_import` loses £90k in year 1). Neighbour availability is not modelled. |
| 10 | News hygiene | **Fixed**, 2 gaps | P `weak_region_news.png`: monthly fault reports, alerts with a reason. Gaps: price-cap news every month (C), and one news item per failed unit (decision 82). |
| 11 | Transport leftovers | **Partly** | P: settings, subsidies and toolbar fixed. Still there: *Cargo Graph* (`town_window.png`), Heightmap / Highscore / Scenario Editor (`main_menu.png`), farm production news (`weak_region_news.png`). |
| 12 | Title, identity, services | **Fixed** | P: logo, title game and version line "OpenGTD ..."; C: survey off, coordinator labelled. New blemish: the "missing 143 sprites" warning. |
| 13 | Company name | **Fixed** | P "Wranville Power", "Tuham Power". |
| 14 | Opposition memory and lock-in | **Partly / worse in effect** | Only the price term has memory (`grid_society.cpp:124-133`). Pylons (capped at 600 = the refusal line, `:110`), pollution (`:112-120`, any CO2 plant, MW-weighted) and blackouts (`:122`) are recomputed monthly with no decay and no positive cause. P: tutorial opposition goes 11 → 40 → 10 % with each outage; `long90` stays at 100 % from 2004 to 2020. Now that failure is fatal, this lock-in ends the game. |
| 15 | Vintage efficiency and aging | **Not** | C `grid_economy.cpp:161` uses `TimerGameCalendar::year`. |
| 16 | Load ramp as a step | **Fixed** | C decision 82 (AGC; a quarter of the change is a step). P: tutorial nadir -1 mHz. |
| 17 | Pylons and wires | **Fixed** | P `pylons_normal.png`, `pylons_closeup.png`. |
| 18 | Overview dashboard | **Partly** | P: 3 coloured KPI lines on top, then the same scrolling text; "per 100 MWh". |
| 19 | Plant picker data | **Not** | P `plant_picker_2020.png`. |
| 20 | Shortage explanation | **Partly** | C: the alert reason "neither" = capacity shortage; P: overview "firm capacity 40 MW, spare 37 MW". No per-island view. |
| 21 | Sound | **Partly** | C decision 73: base-set sounds with news; no OpenSFX. |
| 22 | Regulator calibration | **Partly, new problem** | Fines now scale (C decision 77). Still monthly standards and a bonus for a fault-free month (`grid_regulator.cpp:122-124`). With random outages, a single 3-hour blackout is 18x the 10-minute 2030 standard and is fined at the 40 % cap: P `a2020` pays £1.12M in fines at 99.7-100 % reliability. |
| 23 | Tutorials and main-menu entry | **Not** | C: no entry in `intro_gui.cpp`; P: the tutorial is done in about a month. |
| 24 | Town on one substation | **Not** | C decision 81 keeps the closest-substation attachment. |
| 25 | Voltage proxy | **Not** | C. |

Round-1 §4 ("looks broken"): stranded plants **fixed**; no bankruptcy **fixed** (with the end
screen problem); money overflow **partly** (3 commands still use `INT64_MAX / 4`, P
`pylons_closeup.png`); online services **fixed**; subsidies **fixed** (C); towns never shrink
**fixed** (P `passive50` negative growth, C decision 80); weak region costs nothing **fixed** (P:
-£17,969 a month); screenshot timing **fixed** in the tooling (`gtd_after_days`).

Round-1 quick wins: 1 storms **done**, 2 trip aggregation **done** (per day/month), 3 subsidies
**done**, 4 town window **partly** (Cargo Graph), 5 company name **done**, 6 version **done**, 7
survey **done**, 8 test money **partly**, 9 balance harness **done**, 10 stability overlay
thresholds **not verified**, 11 per MWh **not**, 12 picker format **not**, 13 tariff next month
**replaced** by the monthly average (fine), 14 OpenSFX **not**.

---

## 3. Regressions introduced by round 1

1. **The game-over screen congratulates the player.** `GridRevokeLicence` calls `ShowEndGameChart()` (`grid_regulator.cpp:209`), OpenTTD's end-of-century newspaper: "achieves 'Businessperson' status", a steam train, and the date 31 December 2050 instead of the real one (P `licence_revoked_end_screen.png`). The revocation news is hidden behind it.
2. **The regulator bankrupts reliable grids.** Forced outages (decision 82) now cause short blackouts and frequency events even on an N-1 grid. The monthly standard allows 0 events from 2010 and 10-20 minutes a month, and fines 10 % of revenue per multiple over it, up to 40 % (decision 77). `a2020`: fined in 12 of 15 years, £1.12M in total, at a 12-month reliability of 99.7-100 %; in 2035 the fine (£208k) is larger than the profit. This is the main reason the 2020 start does not pay back, more than N-1 capital. BALANCE.md round 2 could not show it: it was measured before the game rules were merged.
3. **Success ends the game.** Before round 1, 100 % opposition only froze a grid at low reliability. Now the same freeze loses the licence through fines, strikes and insolvency. `long90`: £16.0M in 2005, refused 201 times, insolvent 2020. `long50` is partly a harness limit (the scripted player never reinforces lines), but a human would also be refused heavy upgrades near the 100 % town and must discover cables on their own.
4. **The tutorial now fails its player.** Outages are switched off for single-unit *tests* (`gtd_outages 0`) but not in the shipped tutorial. The first month is fined, and opposition reaches 52 % after each outage (P `a2_tutplay`).
5. **The price cap is the best tariff.** 200 % in 1950 makes 3.1x the profit of 100 %. Before fixed interest it is 1.7x (£99k against £59k), and it stops town growth. But nothing tells the player this, and the cap is the obvious setting for a grid that does not plan to expand.
6. **Price-cap news every month** above the cap (C `grid_regulator.cpp:300-304`, no throttle).
7. **No published balance for the shipped economy.** BALANCE.md's round-2 matrix predates the game rules, and the runs here disagree with it: `auto_2020_4242` has a regulator bonus of £31k in BALANCE.md but is fined here.
8. Not caused by round 1, but now on the first screen: the OpenGFX 7.1 "missing 143 sprites" warning in the main menu.

---

## 4. Top 20 improvements (ranked by player impact per effort)

Effort: S = under 1 day, M = 1-3 days, L = a week or more.

### 1. Opposition that can be won back (memory, decay, positive causes, a way out)
- **Problem.** Opposition is a one-way ratchet. Pylons (capped at exactly the 600 refusal line), pollution and blackouts are recomputed every month, with no memory, no decay and nothing that lowers them. Grids grow, town radii grow over existing pylons, and the town refuses everything. With round 1's failure state, this now ends the game.
- **Evidence.**
  - `grid_society.cpp:96-136`.
  - `long90`: opposition 1000 from 2004, 201 refused expansions, insolvent in 2020.
  - Tutorial: opposition swings 11 → 52 → 11 %.
- **Proposal.**
  - An exponential average for every cause.
  - Reliable, fairly priced supply lowers opposition by a few points a month.
  - A player action "community fund / public consultation": pay a sum to lower opposition over months.
  - Pollution weighted by the plant's CO2 per MWh and by town size.
  - A pylon cap below the refusal line, so pylons alone never block.
  - The refusal error names the main cause and says "underground cable is allowed".
- **Effort.** S-M.
- **Files.** `grid_society.cpp`, `grid_cmd.cpp`, `town_gui.cpp`, `lang/english.txt`.

### 2. A real game-over screen
- **Problem.** The licence loss looks like a victory (regression 1).
- **Proposal.** Replace `ShowEndGameChart()` for revocation with an OpenGTD window showing:
  - the reason and the real date;
  - the last 12 months of reliability, money and strikes;
  - the highest opposition;
  - the buttons "Watch the map", "Load game" and "Main menu".

  Keep the high score for the end year only.
- **Effort.** S.
- **Files.** `grid_regulator.cpp:205-211`, a new window in `grid_gui.cpp`, lang.

### 3. Regulator standards that a good grid can meet
- **Problem.** Outages are random. Monthly standards, 0 allowed events from 2010 and a fine per multiple of the standard turn a single outage hour into a 40 % monthly fine.
- **Evidence.** `a2020`: £1.12M in fines at 99.7-100 % reliability; `long90` about £2M a year.
- **Proposal.**
  - Rolling 12-month SAIDI and event targets (the UK uses about 60 min a year).
  - Fines proportional to energy not supplied (VoLL share).
  - Events from a single unit trip excused when the grid met N-1.
  - The bonus only for beating a tightening target.
  - Then rerun the balance matrix.
- **Effort.** S.
- **Files.** `grid_regulator.cpp`, DEMAND.md §4, BALANCE.md.

### 4. Make the tariff a real decision
- **Problem.** The cap is the best tariff, and the trade-off (lost growth and opposition) is invisible.
- **Evidence.** 100 / 200 / 300 %: £18.8k / £59.1k / £13.4k; at 200 %: 13 vs 19 houses, 78 % opposition.
- **Proposal.**
  - Show in the tariff panel the projected demand, revenue, growth factor and opposition target for the new value.
  - Lower the early cap to about 150 %.
  - Tie licence renewal (every 10-15 years) to average price and reliability, so a high tariff has a long-term cost.
  - Throttle the cap news: once, then quarterly.
- **Effort.** S-M.
- **Files.** `grid_regulator.cpp`, `grid_society.cpp`, `grid_gui.cpp` (overview tariff row).

### 5. The tutorial without random punishment, and a Tutorials entry
- **Problem.** Outages hit the tutorial's single station (3 a year, 62-101 h each). "Fined" shows in month 1. Reserve is never taught. Tutorials are hidden under Load Game.
- **Evidence.** `a2_tutplay`, `tutorial_overview_fined.png`.
- **Proposal.**
  - Outages off (or a second unit) until the tutorial is done.
  - A tutorial step "your plant failed: add reserve" that triggers a scripted outage.
  - A "Tutorials" button on the main menu.
- **Effort.** S-M.
- **Files.** `grid_scenario.cpp`, `grid_plants.cpp` (outage gate), `intro_gui.cpp`, `scenario/opengtd_tutorial.sav`.

### 6. Mid-game content: requests, events, contracts (still the biggest content gap)
- **Problem.** Between builds nothing asks for a decision: 4 builds in 15 years in `a2020`.
- **Proposal** (as in round 1 #5):
  - Industry connection requests with a fee and a deadline.
  - Cold snaps and heat waves.
  - Fuel shocks: 1973, 2022.
  - Miners' strike.
  - New-technology announcements.
  - Town undergrounding requests, which tie into #1.

  Each with a reward or a penalty, on the Goal and Story Book pool.
- **Effort.** L.
- **Files.** New `grid_events.cpp`, `grid_demand.cpp`, `grid_economy.cpp`, lang.

### 7. 2020s economics: pay for reserve
- **Problem.** N-1 doubles the capacity needed. In the gas-and-carbon era the margin is thin, and after #3 the start still may not pay back.
- **Evidence.** BALANCE round 2 (`auto_2020` -£1.1M / -£1.4M), `a2020` -£1.375M.
- **Proposal.**
  - A capacity payment per MW of firm capacity above peak (a capacity market from about 1990).
  - Interconnectors counted as reserve.
  - A regulated return on grid assets.
- **Effort.** M.
- **Files.** `grid_economy.cpp`, `grid_regulator.cpp`, BALANCE.md.

### 8. Rerun and extend the balance matrix on combined `main`
- **Problem.** No table shows the shipped economy, and the scripted player never reinforces, so long runs measure the harness.
- **Proposal.**
  - Teach `gtd_balance_report play` to upgrade overloaded spans (heavy, or cable near refusing towns).
  - Add 30- and 40-year runs with targets (solvent, reliability above 99 %).
  - Rerun `tools/balance_matrix.sh`.
- **Effort.** M.
- **Files.** `grid_plant_console.cpp`, `tools/balance_matrix.sh`, BALANCE.md.

### 9. Town load across several substations
- **Problem.** A whole town hangs on one bus, so big towns need one 200-1,500 MW injection point. That is the physical reason long games overload trunks (`long50` 1966).
- **Proposal.** Split the load between the player's substations in range, weighted by houses. A second substation becomes the natural reinforcement.
- **Effort.** M.
- **Files.** `grid_sim.cpp` (topology), `grid_society.cpp`, town GUI.

### 10. Plant picker with decision data
- **Problem.** Unchanged since round 1 (`plant_picker_2020.png`).
- **Proposal.**
  - Variable cost per MWh now (fuel plus carbon).
  - Fixed O&M per year.
  - Forced outage rate and repair time (new and decisive since decision 82).
  - A levelised cost.
  - One currency format.
- **Effort.** S-M.
- **Files.** `grid_gui.cpp`, `grid_plant_types.cpp`, lang.

### 11. Overview as a dashboard
- **Problem.** The KPI lines help, but the rest is a scrolling text wall with prices "per 100 MWh".
- **Proposal.**
  - Tiles for reliability, N-1 margin, money, regulator strikes (x/12), worst opposition with its cause, and CO2.
  - Tabs for the rest.
  - Prices per MWh.
- **Effort.** M.
- **Files.** `grid_gui.cpp`, lang.

### 12. An N-1 / reserve indicator and a regulator reserve check
- **Problem.** The player must infer N-1 from outages.
- **Proposal.**
  - Overview and probe show "largest unit X MW; peak fits without it: yes/no" per island.
  - The regulator warns before it fines.
- **Effort.** S.
- **Files.** `grid_gui.cpp`, `grid_probe_gui.cpp`, `grid_regulator.cpp`.

### 13. Vintage efficiency, aging and retirement
- **Problem.** Still no replacement decisions before the carbon price (`grid_economy.cpp:161`).
- **Proposal.** As round 1 #15, and tie it to the outage rate: overdue or old plants fail more often.
- **Effort.** M.
- **Files.** `grid_economy.cpp`, `grid_plants.cpp`, saveload.

### 14. The remaining OpenTTD leftovers
- **Evidence.** The town window's *Cargo Graph*; Play Heightmap, Highscore Table and Scenario Editor in the main menu; farm production news.
- **Proposal.** Hide them, or gate them behind an "expert" flag; filter `NewsType::IndustryChange` for non-power industries.
- **Effort.** S.
- **Files.** `town_gui.cpp`, `intro_gui.cpp`, `industry_cmd.cpp` / news settings.

### 15. The "missing 143 sprites" warning
- **Problem.** The warning is the first thing a new player reads.
- **Proposal.** Check which sprites OpenGFX 7.1 lacks (probably new OpenTTD 15/16 sprites the game never draws), and suppress the warning for a known-good list or ship the fillers.
- **Effort.** S.
- **Files.** `gfxinit.cpp`, `intro_gui.cpp`.

### 16. Unit failure news: aggregate and explain
- **Problem.** There is one news item per failed unit (decision 82), and the regulator warning does not say that an outage caused it.
- **Proposal.** Fold unit failures into the daily/monthly fault report with "X MW out for about N hours; reserve covered / did not cover".
- **Effort.** S.
- **Files.** `grid_news.cpp`.

### 17. Voltage proxy for long radials
- **Problem.** Unchanged since round 1 #25. More relevant now that 33 kV lines are cheap: 50 MW over 20 tiles of 33 kV would be a severe voltage drop.
- **Effort.** M.
- **Files.** `grid_sim.cpp`, `grid_line_types.cpp`.

### 18. Transformer cost where voltage classes meet
- **Problem.** The 33/132/400 kV classes join at any substation for free. The real cost is a 400/132 kV transformer of about £5-10M.
- **Proposal.** A substation pays a transformer per pair of classes it connects. This makes a 400 kV backbone a real investment decision.
- **Effort.** S-M.
- **Files.** `grid.cpp` (structure cost), `grid_cmd.cpp`, `grid_prices.h`.

### 19. Stability read-outs that agree with themselves
- **Problem.** "Damping 100 % UNSTABLE" in the weak region (`weak_region_news.png`). The weak and stability scenarios still collapse about 600 times a month untouched (decision 82 notes they need retuning).
- **Proposal.** Show "growing oscillation" instead of a damping figure when unstable, and retune the two scenarios so that the puzzle remains but is legible.
- **Effort.** S.
- **Files.** `grid_gui.cpp`, `grid_dynamics.cpp`, `tests/headless/mk_weak`, `mk_stability`.

### 20. Sound
- **Problem.** No OpenSFX; news sounds only.
- **Proposal.** Fetch OpenSFX. Add a breaker clunk on local trips, a hum drop on collapse, and a cash sound for regulator bonuses.
- **Effort.** S.
- **Files.** `tools/fetch_opengfx.sh`, `grid_news.cpp`.

---

## 5. Quick wins (each under about 1 hour)

1. **End screen**: for a revoked licence, show a news item plus an OpenGTD message box instead of `ShowEndGameChart()` (`grid_regulator.cpp:209`); in any case don't show "Businessperson" with the date 2050.
2. **Test money**: replace the three remaining `INT64_MAX / 4` with `GridGiveTestMoney` (`grid_linetype_console.cpp:578`, `grid_regress_console.cpp:474,555`).
3. **Price-cap news throttle**: announce only when the clawback starts or the cap changes (`grid_regulator.cpp:300-304`).
4. **Refusal error with a hint**: "... public opposition in {TOWN} is too high ({NUM} %, mostly {cause}). Underground cable is still allowed." (`english.txt:6168`).
5. **Pylon opposition cap below the refusal line** (`grid_society.cpp:110`: 600 → 450), so pylons alone never lock a town.
6. **Tutorial without outages** until the last step (the existing `gtd_outages` switch as scenario state).
7. **Tariff per MWh** (`STR_GRID_OVERVIEW_TARIFF`, `english.txt:6160`).
8. **Plant picker currency**: one `{CURRENCY_LONG}` format.
9. **Hide the Cargo Graph button** in the town window and the Heightmap / Highscore / Scenario Editor buttons in the main menu.
10. **Events allowed per month from 2010: 1 instead of 0** (`grid_regulator.cpp:61-62`) as a stop-gap before #3.
11. **Farm production news off** by default in OpenGTD (news display setting for industry changes of non-power industries).
12. **"Damping 100 % UNSTABLE"**: print "growing oscillation" when the run is unstable.

## Positives to keep

- The round-1 fixes were broad and careful: each came with a decision record, tests and measurements. The stranded-plant fix and the N-1 balance player are solid.
- The grid finally looks like a power grid at every zoom level (`pylons_*.png`), and the main menu is clearly OpenGTD.
- The news now reports what matters, at a sane rate, with a cause (`weak_region_news.png`).
- Losing is possible and comes with warnings (6 strikes, then 12). Round 2's job is to make winning sustainable.
