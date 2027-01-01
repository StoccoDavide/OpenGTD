# OpenGTD self-assessment, round 1 (2027-01-01)

This review looks at OpenGTD as a game, from two seats: a demanding game designer and a
power-systems engineer. It covers `main` at `a0e3c88`, built RelWithDebInfo on macOS and
played headlessly. No game code was changed. Every point cites evidence: file:line,
numbers from runs, or screenshots in `docs/opengtd/img/assessment_1/`.

## Runs made for this review

All runs used `tools/headless_run.sh` or `tools/balance.sh`, and their logs are in `run/` (gitignored).

| Run | What | Key numbers |
|---|---|---|
| `a_econ` | New 1950 game with industries; `gtd_econtest` takes over the map power station nearest the largest town; passive for 6 years | Build cost £133,589 with a £2M loan taken. Profit £24k (1952) to £67k (1955), mostly eaten by £40k/yr interest on idle loan. Town 559 to 855 pop in 6 years. Opposition 2.4-6.9 % (logged as permille 24-69), reliability 100 %. Swing simulation ran in 15,554 of 53,328 hours; last event nadir -3 mHz (damping 7-8 %). |
| `passive50` | `BALANCE_PLAY=0 tools/balance.sh passive50 1950 4242 30 auto` | Reliability 100 % to 37 %. **Money -£33.2M in 1979, company never goes bankrupt**. Population 2,629 to 5,343 in 28 years (against 3x in 10 years for `auto_1950`). Opposition settles at 56 % (562 permille, just under the 60 % refusal line), driven by blackouts. |
| `long50` | `tools/balance.sh long50 1950 4242 80 auto`, the first single game from 1950 into the carbon era | Fine to 1965. In 1965 the harness's new substation 6010 fails to connect, and that unit plus the next 3 (sites 5755, 6011, 5756, 1966-67) attach to it: **4 coal units (120 MW) stranded**, so the reported `firm_mw=380` overstates connected capacity. At the same time the grid outgrows its lines: 92 trips in 1966, then about 800 trips per year (48,657 by 2026). Reliability 27 %, opposition 100 % (refusing) from 1966. **Money -£1.41 billion in 2026**, still playing. |
| `long90` | `tools/balance.sh long90 1990 4242 40 auto` | Reliability 100 % to 60 % with **0 trips** and firm capacity above peak. Diagnosed with `a_probe90` (below): every expansion after 1997 sits within 5 tiles of substation 35798 (214,139), which failed to connect in 1998. That is 4 CCGT units stranded by 2005 and **8 units (320 MW, about £6M) by 2024**. Connected capacity stays at 200 MW from 1997 to 2030 while the peak rises to 470 MW. Opposition 100 % (refusing) from 2001. |
| `a_probe90` | Same game to 2005 with `gtd_plants`, `gtd_probe all`, `gtd_hourlog 1` | `thermal_out=200000` kW flat from 06:00 to 22:00 while load is 231-305 MW. Plants 5-8 output 0. `GTD_PROBE_ALL ... islands=2`: bus 35798 is a separate island with gen 0. |
| `a_weak` | Weak-region scenario, played passively for 6 months | **134 collapses per month** (about 4.5 per day), reliability 83-87 %, opposition 71 %. Net money loss only about £3-5k per month against £1.32M cash. |
| `a_tutplay` | First tutorial with `gtd_tutorial_autoplay` | All 6 steps done within 2 game months (about 2 minutes at 1x). |
| `a_tut`, `a_menu`, `a_showcase`, `a_plants` | Screenshots at 1280x720 | See the images below. |

Timescale: 74 ticks per day at about 27 ms per tick is about 2 s per game day, 1 min per month and
12 min per year at 1x. One grid hour is about 3 ticks.

Screenshots (palette PNG, all under 150 KB):

| File | Shows |
|---|---|
| `img/assessment_1/main_menu.png` | Main menu: OpenTTD logo, OpenTTD title game with trains and lorries, "OpenTTD \<rev\>" version line, OpenTTD survey prompt |
| `img/assessment_1/tutorial_start.png` | First tutorial at start: Power Grid toolbar and "Unnamed Story Book" |
| `img/assessment_1/town_window_passengers.png` | Town window: "Passengers last month", "Mail last month", *Cargo Graph* next to the Electricity lines |
| `img/assessment_1/toolbar_overview.png` | Text-only grid toolbar; the overview as a scrolling wall of text; empty dark-red slots in the main toolbar |
| `img/assessment_1/wires_max_zoom.png` | A 1-pixel single black wire through buildings at the closest zoom, and a garbled pylon |
| `img/assessment_1/weak_region_stability.png` | Stability overlay: a red square at the collapsing town, and a long line almost invisible |
| `img/assessment_1/subsidy_news_stats.png` | Statistics window (good), with the news ticker "Offer of subsidy expired: Mail from ..." |
| `img/assessment_1/plant_picker_2020.png` | Plant picker: a text list with no running cost, no icons and mixed "£1,125 k" / "£600,000" formats |

---

## 1. Scorecard

| Area | Score | Justification |
|---|---:|---|
| **Fun and pacing** | **4** | The first 5 minutes are good: tutorial, pick a site, build the first line. Then the game goes quiet: the `auto_1950` player builds in 1950, 1954, 1956 and 1958 (BALANCE.md), about **one decision per 30 real minutes**. The `a_econ` grid needs no decision at all for 6 years. Nothing happens that is not caused by growth. There are no requests, no outages of plants and no events beyond storms. Dominant strategies exist: map-station takeover, max tariff, heavy lines, import-only interconnectors (see §2). The end game (30+ years) breaks down into line trips unless the player rebuilds trunks by hand, and failure has no end state. |
| **Onboarding** | **6** | A good Story Book tutorial with scroll buttons (`tutorial_start.png`), an extensive manual (913 lines), and in-game help via "?". But the tutorial ends after 2 game months and never teaches building a plant, line loading, line types or interconnectors. The stability and economy tutorials are separate files under *Load Game* with no "Tutorial" entry on the main menu. The Power Grid toolbar is text-only with 17 buttons. |
| **Realism of the power system** | **5** | Strong core: DC flow validated against hand cases, swing equation validated against analytic periods, merit order with ramps and must-run, a historic fuel and carbon market. What an engineer notices at once: no losses, no N-1 or reserve, no forced outages of generators, no voltage or reactive power, line ratings not tied to voltage levels, the hourly load ramp treated as a step disturbance, and proportional load sharing instead of selective shedding. Details in §2. |
| **Economy and balance** | **5** | 10-year balance across eras is tuned (BALANCE.md). But taking over a map station costs about £134k against £1.65M for your own plant. The tariff has no demand response, so 300 % roughly triples revenue. An import-only interconnector is profitable before 2005. Efficiency is by the current year, so old plants never age. The long runs show no balance beyond about 300 MW, because the game has nothing to move players into a second grid layer. BALANCE.md's long-run conclusions may be contaminated by a harness bug (stranded units, §4): it happened in both long runs made here. |
| **Visuals** | **4** | Procedural plants and wind/solar look decent (`plant_picker_2020.png`). Wires are a single 1-px black line at all zooms, drawn through buildings (`wires_max_zoom.png`). Pylons are identical for all line types (PROGRESS TODO 1). Long lines are nearly invisible on grass (`weak_region_stability.png`). The main menu is pure OpenTTD (`main_menu.png`). |
| **UI and OpenTTD leftovers** | **4** | Town window: Passengers, Mail, Cargo Graph. Subsidy news about Mail. Company "Unnamed" (status bar and "Unnamed Story Book"). Settings still have the Vehicles, Limitations and AI pages (`settingentry_gui.cpp:723,754,873`) and no grid page. The main menu offers Highscore, Heightmap, Scenario Editor and Online Content (OpenTTD's BaNaNaS). The main toolbar shows empty dark-red slots where transport buttons were. The overview is a text dump and prices are shown "per 100 MWh". |
| **Feedback (news, windows, overlays, sound)** | **5** | Good instruments: probe, phase-angle overlay, statistics pages, and the regulator verdict. But there is one trip news per trip (about 800 per year in `long50`), and storm news for storms anywhere on the map (`grid_weather.cpp:127-134`). The `long90` reliability collapse from a stranded plant gave **no news at all** (0 trips, 0 events). The only sound is construction (`grid_gui.cpp:644`), and no sound set is shipped. The stability overlay turns yellow on a normal morning: 7 % damping at a -3 mHz nadir in `a_econ`. |
| **Stability and robustness** | **7** | No crash or hang in about 135 game years of headless play. Deterministic, with a big test suite. However: no bankruptcy (money -£1.41bn), test console commands hand out INT64_MAX/4 money in single player, plants silently attach to isolated substations, and the game is still wired to OpenTTD's survey, server-list and content services. |

Overall: a technically impressive simulation core with thin game design on top. The
simulation is deeper than the decisions it asks the player to make.

---

## 2. Top 25 improvements, ranked by player impact per effort

Effort: S = under 1 day, M = 1-3 days, L = a week or more.

### 1. A failure state: bankruptcy and game over
- **Problem.** Running a grid into the ground has no end. Money goes to minus billions and the game continues. Failure is neither fair nor final, because it doesn't exist.
- **Evidence.**
  - `passive50`: money -£33.2M in 1979.
  - `long50`: -£1.41bn in 2026, still "playing".
  - OpenTTD never bankrupts the local company in single player (`src/economy.cpp:615-616`, "If we are in singleplayer mode, leave the company playing").
- **Change.** After N quarters of negative net worth beyond the loan limit, the regulator revokes the licence: a game-over screen with a summary. As a softer alternative, forced administration: assets sold, the player restarts with a new company.
- **Effort.** S-M.
- **Files.** `src/economy.cpp` (CompanyCheckBankrupt), `src/grid/grid_regulator.cpp`, `src/lang/english.txt`.

### 2. Plants attach silently to isolated substations (harness bug and UX gap)
- **Problem.** A plant connects to the *closest* own substation within 6 tiles, even one with no line. The player sees no warning. The balance harness reports such units as firm capacity.
- **Evidence.**
  - `grid_sim.cpp:198-221` (closest, no connectivity check).
  - `long90` / `a_probe90`: 8 units (320 MW) stranded by 2024; reliability 100 % to 60 % with 0 trips; `thermal_out` capped at 200 MW while load peaked at 305 MW in 2005.
  - `long50`: 4 coal units (120 MW) stranded in 1965-67.
  - `grid_plant_console.cpp:746` logs "not connected" but goes on building units there.
- **Change.** Three parts:
  - Prefer a substation in an island with load.
  - Warn in the structure window and the news ("Plant X is not connected to any customer").
  - In `gtd_balance_report play`, stop expanding at a failed site and count only connected capacity. Then re-run `tools/balance_matrix.sh`.
- **Effort.** S.
- **Files.** `grid_sim.cpp`, `grid_plant_console.cpp`, `grid_gui.cpp`, `docs/opengtd/BALANCE.md`.

### 3. Tariff without demand response (dominant max tariff, month-boundary exploit)
- **Problem.** Revenue scales linearly with the tariff and demand ignores price. The only costs are capped: price opposition is at most 40 %, below the 60 % refusal line, and growth gets slower. Opposition is sampled once a month, so a tariff lowered just before the 1st and raised just after carries no price opposition at all. There is no cooldown on the command.
- **Evidence.**
  - `grid_economy.cpp:295` (sales times tariff).
  - `grid_society.cpp:82-83` (opp_price `min(400, (t-100)*2)`), `:130`, `:157-159`.
  - `grid_cmd.cpp:224-233`: no cooldown.
  - `gtd_cmdtest` confirms exact doubling at 200 %.
  - `a_econ` year 2: sales £124k, fuel £39k, O&M £25k, interest £40k, profit about £20k. At 300 %: sales £372k, profit about £268k (13x).
- **Change.** Four parts:
  - Price elasticity of demand (e.g. -0.3) and of growth.
  - Opposition with memory: an exponential average.
  - Tariff changes take effect next month, or are limited to one change per quarter.
  - A regulated price cap that falls over the eras (RPI-X), so the regulator limits the tariff.
- **Effort.** M.
- **Files.** `grid_society.cpp`, `grid_demand.cpp`, `grid_cmd.cpp`, `grid_economy.cpp`, docs.

### 4. Forced outages of generators, reserve margin and N-1
- **Problem.** Plants never fail, so reserve, redundancy and interconnectors for security have no purpose. The engineer's core question ("what if my biggest unit trips?") never comes up. N-1 is the single most important planning rule in real grids.
- **Evidence.**
  - `grep -i 'outage|breakdown|forced' src/grid` gives nothing.
  - Dynamics run only on line trips or load ramps (`grid_sim.cpp:637-700`, DECISIONS 16).
- **Change.** Three parts:
  - A per-technology forced outage rate: coal about 8 %, nuclear about 5 %, CCGT about 4 % per year of hours, with a repair time of days.
  - The unit trip is the disturbance fed into the swing simulation.
  - The regulator checks a reserve margin (largest unit plus x %), with an N-1 hint in the overview.
- **Effort.** M.
- **Files.** `grid_plants.cpp`, `grid_sim.cpp`, `grid_dynamics.cpp`, `grid_regulator.cpp`, `grid_plant_types.cpp`.

### 5. Mid-game content: requests, events and contracts
- **Problem.** After the first grid, the player only waits for growth.
- **Evidence.**
  - `a_econ`: 6 years with no decision needed.
  - `auto_1950_4242`: 4 builds in 10 years.
  - News types are storm, trip, collapse, carbon and regulator only (`grep AddNewsItem src/grid`).
- **Change.** A request system (Goal and Story Book pool already used):
  - "New steelworks near X needs 30 MW by 1962, pays a connection fee."
  - "Town Y demands undergrounding of the line through its centre."
  - Cold snap or heat wave (demand +25 % for a week), miners' strike (coal price x2), drought (hydro -50 %), fuel embargo (1973), new-technology announcements.
  - Each event has a deadline and a reward or penalty.
- **Effort.** L.
- **Files.** New `grid_events.cpp`, plus `grid_scenario.cpp`, `grid_demand.cpp`, `grid_economy.cpp`, lang.

### 6. Line losses
- **Problem.** No I²R losses, so long lines, low-voltage lines and remote plants cost nothing extra. At 66 kV, 200 MW over 22.5 km loses about 10 % (I = 1.75 kA, R about 2.25 Ω). An engineer notices this at once.
- **Evidence.** `grep -i loss src/grid` gives nothing. The DC flow (`grid_flow.cpp`) has no resistance.
- **Change.** Per-branch loss = r·P²·length from the line type, added to the load of the island (iterate once or use loss factors). Show losses in the overview, probe and statistics. Losses pay for heavy lines and near-load generation.
- **Effort.** M.
- **Files.** `grid_line_types.cpp`, `grid_sim.cpp` (GridDispatchHourIsland), `grid_probe_gui.cpp`, `grid_economy.cpp`.

### 7. Line types tied to voltage levels, with rebalanced prices
- **Problem.** Heavy is the cheapest per MW and the most storm-proof, so it dominates every trunk. Light is the dearest per MW. Prices come from 66 kV references, yet 500 MW is a 275-400 kV double circuit.
- **Evidence.**
  - MANUAL §6 and `grid_line_types.cpp`: price per MW per tile is light 0.0062, standard 0.0050, heavy 0.0048, cable 0.025 (in units of the standard price).
  - Storm odds: heavy 1 in 67 versus standard 1 in 40.
  - `grid_prices.h:57-61` (66 kV references).
- **Change.** Name the classes by voltage: 33 kV wood pole about 40 MW, 132 kV about 150 MW, 400 kV double circuit about 1,500 MW. Price them per km from the ECONOMICS references (400 kV about 2M/km, 8x 66 kV). Add a transformer cost when voltage classes meet at a substation, and losses that fall with voltage (#6). The outcome: low voltage for distribution, high voltage for bulk power, a real trade-off.
- **Effort.** M.
- **Files.** `grid_line_types.cpp`, `grid_prices.h`, `grid_sim.cpp`, manual.

### 8. Map power station takeover is free
- **Problem.** Taking over a map station costs only a substation and a line, so new plants are never the right first move.
- **Evidence.**
  - `a_econ`: £133,589 against £1.65M for your own 30 MW coal (ECONOMICS worked example).
  - MANUAL §7: "by far the cheapest way to start".
- **Change.** Three parts:
  - Charge a purchase price, e.g. 50 % of a new plant of that size, or a lease per MW.
  - Give map stations an age, with retirement and lower efficiency.
  - Let another company's bid matter.
- **Effort.** S.
- **Files.** `grid_sim.cpp` (GridFindPlantSubstation / ownership), `grid_economy.cpp`, `grid_cmd.cpp`.

### 9. Import-only interconnectors are a money machine before 2005
- **Problem.** The market price averages about 1.5x coal fuel: £36-72 per MWh (2020s £) before 2005, well below the £150 standard tariff. Evening peaks in a dear year can pass the tariff (yearly and daily multipliers up to 1.15 × 1.1), but the average margin is large. Whatever is missing is imported rather than shed, so an edge town with a 100 MW link (£240k at Low) and no plant has 100 % reliability and a stiff frequency.
- **Evidence.**
  - `grid_interconnector.cpp:86-99`.
  - MANUAL §8: "whatever is still missing is imported rather than shed".
  - REPORT: "served 20 of 20 MW through the link".
  - BALANCE: coal fuel £24-48/MWh before 2005.
- **Change.** Three parts:
  - A capacity charge or a use-of-system fee per MWh.
  - Scarcity pricing when imports exceed x % of the link for hours (import price up to VoLL).
  - Neighbour availability below 100 %: the link can be unavailable in the neighbour's own peak.
- **Effort.** S.
- **Files.** `grid_interconnector.cpp`, `grid_plants.cpp` (dispatch).

### 10. News and alert hygiene
- **Problem.**
  - One news item per line trip: about 800 per year in `long50`, with cascades adding more.
  - Storm news for storms anywhere on the map, about 6 per year, most far from the grid.
  - Silence when reliability collapses for non-trip reasons (`long90`).
- **Evidence.** `grid_sim.cpp:481-484`, `grid_weather.cpp:127-134`, `long50` trips_total, `long90` events 0 / trips 0 with 60 % reliability.
- **Change.** Four parts:
  - Aggregate trips into one "N lines tripped in X, Y MW shed" item per cascade or hour.
  - Storm news only when the storm radius covers your spans.
  - A monthly "Grid report" news item when reliability drops more than 2 points, with the reason (generation short / line limit / collapse).
  - A "shortage" news item when an island can't meet demand.
- **Effort.** S.
- **Files.** `grid_sim.cpp`, `grid_weather.cpp`, `grid_society.cpp`, lang.

### 11. Remove OpenTTD transport leftovers from the UI
- **Evidence.**
  - Town window Passengers, Mail and Cargo Graph (`town_window_passengers.png`, `town_gui.cpp`).
  - Subsidy news "Offer of subsidy expired: Mail from..." (`subsidy_news_stats.png`).
  - Settings pages Vehicles, Limitations and AI (`settingentry_gui.cpp:723,754,873`).
  - Main menu Highscore, Heightmap and Scenario Editor.
  - Dark-red empty slots in the main toolbar (`toolbar_overview.png`; `toolbar_gui.cpp:1557-1578` keeps the old widths).
  - `gtd_show station`.
- **Change.** Three parts:
  - Hide those rows and pages.
  - Default `difficulty.subsidy_multiplier` and subsidies off, and skip subsidy generation.
  - Collapse the toolbar spacers.
- **Effort.** S-M.
- **Files.** `town_gui.cpp`, `subsidy.cpp`, `settingentry_gui.cpp`, `toolbar_gui.cpp`, `intro_gui.cpp`, `table/settings/difficulty_settings.ini`.

### 12. Title screen, identity and network endpoints
- **Problem.** The game still presents itself as OpenTTD. It asks, in OpenTTD's name, for consent to send a survey to OpenTTD's servers, and lists multiplayer games on OpenTTD's coordinator.
- **Evidence.**
  - `main_menu.png`: OpenTTD logo, a transport title game, "OpenTTD \<rev\>".
  - `openttd.cpp:322` loads upstream `opntitle.dat`; `english.txt:2261` is `STR_INTRO_VERSION :OpenTTD {REV}`; `english.txt:547` is "About 'OpenTTD'".
  - The survey prompt says "OpenTTD will transmit a survey" and posts to `https://survey-participate.openttd.org/` (`network/core/config.cpp:63`).
  - Multiplayer uses `coordinator.openttd.org` (`:23`).
  - Online Content serves OpenTTD vehicles and AIs.
- **Change.** Six parts:
  - Ship an OpenGTD title save: a lit grid with no vehicles.
  - Replace the logo sprite.
  - Change the version string to "OpenGTD".
  - Disable the survey, or point it to the project's own server.
  - Use a separate coordinator or disable public listing.
  - Hide Online Content.
- **Effort.** M.
- **Files.** `media/baseset/opntitle.dat`, `intro_gui.cpp`, `lang/english.txt`, `network/core/config.cpp`, `network/network_survey*.cpp`.

### 13. Company name and first impression
- **Problem.** The company is "Unnamed": it appears in the status bar, "Unnamed Story Book" and the statistics dropdown (`tutorial_start.png`, `subsidy_news_stats.png`).
- **Change.** Name the company "\<nearest town\> Power" at creation and in the scenarios (PROGRESS TODO 3).
- **Effort.** S.
- **Files.** `company_cmd.cpp` or `grid_scenario.cpp`, `grid_console.cpp` (gtd_company).

### 14. Opposition: no memory, monthly snapshots, and a lock-in once it passes 60 %
- **Problem.** Opposition is recomputed from scratch at the start of each month:
  - Pollution uses the plant output of that single hour, not the month's energy.
  - The blackout cause uses last month only, so a month without blackouts erases it completely.
  - The price cause uses the tariff of that moment (see #3).

  Nothing good (reliable, cheap power) lowers it. In grown grids it sits at 100 % and the town refuses all construction, the very reinforcement that would fix it.
- **Evidence.**
  - `grid_society.cpp:55-85`.
  - `long90` opposition 1000 permille (100 %) from 2001, `long50` from 1966.
  - `passive50` settles at 562 permille (56 %), just under the refusal line of 600 (`grid_society.cpp:39`).
- **Change.** Three parts:
  - Use the monthly energy, not the current output.
  - Scale pollution by town size and the plant's emission technology.
  - Give opposition inertia (an exponential moving average) and positive causes: reliable, cheap power lowers it.
- **Effort.** S.
- **Files.** `grid_society.cpp`.

### 15. Vintage efficiency, plant aging and retirement
- **Problem.** Every coal or oil plant (and map station) gets the current year's steam efficiency, so a 1950 plant runs at 2020 efficiency. Nothing ages or retires, so there is no replacement decision until the carbon price.
- **Evidence.** `grid_economy.cpp:150-160` (`GridPlantEfficiency` uses `TimerGameCalendar::year`).
- **Change.** Three parts:
  - Store the build year and use the efficiency of that year.
  - Plant life: coal 40, CCGT 30, nuclear 40-60 years, with a rising outage rate (#4) and maintenance.
  - A "life extension" or "repower" command.
- **Effort.** M (savegame version).
- **Files.** `grid_sim.h` (GridPlant), `grid_economy.cpp`, `grid_plants.cpp`, `saveload/grid_sl.cpp`.

### 16. Replace "hourly load ramp as a step" in the dynamics
- **Problem.** The swing simulation treats the hour-to-hour demand change (above 8 %) as an instantaneous load step. Real morning ramps take tens of minutes and are followed by AGC, so they never cause collapses. The result is a 7 % damping and yellow stability squares every morning in a healthy grid, and collapses every morning in the weak region. The realistic 15-s disturbance is a generator or line trip.
- **Evidence.**
  - `grid_sim.cpp:665-690` (`load_before` from `prev_curve`).
  - DECISIONS 16.
  - `a_econ` dyn_runs 15,554 in 53,328 hours; last event nadir -3 mHz with 7-8 % damping.
  - `a_weak` 134 collapses per month.
- **Change.** Three parts:
  - Use unit trips (#4), line trips and storm faults as the disturbances.
  - Model ramps with a secondary control (AGC) term, and penalise only lack of ramping capacity.
  - Keep the weak-region puzzle by giving it a unit trip.
- **Effort.** M.
- **Files.** `grid_sim.cpp`, `grid_dynamics.cpp`, scenarios, tests `dyn_*`, `weak*`.

### 17. Distinct pylons and three-phase wires per line type
- **Problem.** One pylon sprite, one 1-px wire; the user's own TODO 1.
- **Evidence.** `wires_max_zoom.png`; `weak_region_stability.png` (a 45-tile line almost invisible).
- **Change.** As in PROGRESS TODO 1, plus: wires at least 2 px at zoom 0-1, and a lighter colour on dark grass.
- **Effort.** L.
- **Files.** `viewport.cpp`, `grid_gui.cpp` (drawing), the object draw procedures.

### 18. Overview window as a dashboard
- **Problem.** 25+ lines of text in a scrolling window, with prices "per 100 MWh" and key numbers hidden below the fold (`toolbar_overview.png`).
- **Change.** Three parts:
  - KPI tiles: reliability, margin (peak against firm capacity), money this month, CO2 intensity, regulator verdict, opposition of the worst town.
  - Tabs for Ledger / Dynamics / CO2.
  - Prices per MWh.
- **Effort.** M.
- **Files.** `grid_gui.cpp`, `grid_economy.cpp`, `grid_carbon.cpp`, lang.

### 19. Plant picker with decision data
- **Problem.** The plant picker shows build price and CO2 only. There is no running cost per MWh, fuel outlook or typical capacity factor, the number formats are mixed ("£1,125 k" against "£600,000"), and there are no icons (`plant_picker_2020.png`).
- **Change.** Add columns for variable cost (fuel plus carbon) now, maintenance per year and a levelised cost estimate, and a tooltip with siting rules. This turns the merit order into a visible trade-off.
- **Effort.** S-M.
- **Files.** `grid_gui.cpp`, `grid_plant_types.cpp`, lang.

### 20. Explain shortages: generation adequacy and the "margin" overlay
- **Problem.** The player can't see that an island is short of generation, as opposed to short of line capacity. `long90` fell to 60 % with no trips and no message.
- **Change.** Three parts:
  - An overlay or probe line per island: demand peak against available capacity, spare MW.
  - Town window: "shortage hours last month: generation / line limit".
  - Tie it to #10.
- **Effort.** S-M.
- **Files.** `grid_sim.cpp`, `grid_probe_gui.cpp`, `grid_gui.cpp`, `town_gui.cpp`.

### 21. Sound
- **Problem.** The only sound is construction (`grid_gui.cpp:644`). Trips, collapses, storms and regulator fines are silent, and no sound base set is fetched (`tools/fetch_opengfx.sh` gets graphics only).
- **Change.** Fetch OpenSFX. Play breaker clunks on trips, a hum drop on collapses, thunder on storms and a cash sound on the regulator bonus.
- **Effort.** S.
- **Files.** `grid_sim.cpp`, `grid_weather.cpp`, `tools/fetch_opengfx.sh`, packaging.

### 22. Regulator calibration and the free bonus
- **Problem.** The standards are per *month* (240 min in 1950, 20 in 2010, 10 in 2030), which is 2,880 / 240 / 120 min per year. The UK today is about 60 min per year. A fault-free grid also collects a 4-5 % bonus every month: in `auto_2000_4242` the regulator line is always negative, a £0.06-0.17M yearly gift. The event fine is capped at 5 × 3 %, so 134 collapses per month cost the same as 5 (`a_weak`).
- **Change.** Three parts:
  - Annual SAIDI/SAIFI targets, checked monthly on a rolling 12 months.
  - A bonus only for beating a tightening target.
  - Fines proportional to energy not supplied (VoLL share) with no event cap.
- **Effort.** S.
- **Files.** `grid_regulator.cpp`, DEMAND.md §4.

### 23. Tutorials beyond the first grid, and a Tutorials entry on the main menu
- **Problem.** Tutorial 1 ends after 2 game months. Plants, loading and line types, the planner, interconnectors and CO2 are never walked through. Tutorials are hidden under *Load Game*.
- **Evidence.** `a_tutplay`; MANUAL §18.
- **Change.** Three parts:
  - A "Tutorials" button on the intro window listing the 3 tutorials plus 2 new ones: "Build your own plant and grow" (plant picker, loading overlay, rebuild to heavy) and "The carbon era" (2005 start: retire coal, add CCGT, wind and storage, meet the 2020 target).
  - An objective-driven campaign of scenarios (1950 / 1975 / 2005).
- **Effort.** M-L.
- **Files.** `grid_scenario.cpp`, `intro_gui.cpp`, `scenario/`, lang.

### 24. Town supply granularity (one substation per town)
- **Problem.** A whole town is one load at one substation within 12 tiles. A city of 20,000 inhabitants is 200-600 MW on one bus: it must be fed by heavy lines into one point and has no distribution layer. This is why every long run breaks down at about 300 MW per substation (`long50` from 1966; BALANCE "Limitation").
- **Change.** Split town load across all own substations within range, weighted by houses near each. This lets the player reinforce by adding a second substation, a natural and visible mid-game action.
- **Effort.** M.
- **Files.** `grid_sim.cpp` (GridRebuildTopology town attachment), `grid_society.cpp`, town GUI.

### 25. Voltage proxy for long radial lines
- **Problem.** The game has no voltage, so long weak radials are fine as long as they stay under their thermal rating. At the game's own susceptance (20,000 MW/rad per tile divided by length, `grid_sim.cpp:370`), a standard line of 45 tiles carrying its 200 MW rating needs 0.45 rad (26°). On a 66 kV-class line that would mean a severe voltage drop and reactive-power demand; real planners limit such transfers well below the thermal rating.
- **Change.** A simple limit: above a per-type angle or length×loading limit, "voltage collapse risk", which curtails transfer. Optional capacitor or SVC structure as the fix.
- **Effort.** M.
- **Files.** `grid_sim.cpp`, `grid_line_types.cpp`, `grid_probe_gui.cpp`.

---

## 3. Quick wins (each under about 1 hour)

1. **Storm news only for storms that cover your spans.** `grid_weather.cpp:127-134`: check `DistanceMax(span, storm_tile) <= radius` for any own span before `AddTileNewsItem`.
2. **One trip news per hour or cascade.** Collect trips in `GridTripBranch` (`grid_sim.cpp:465-487`) and emit one item after the protection loop with the count and the worst loading.
3. **Subsidies off.** Skip subsidy generation (`subsidy.cpp`, the monthly loop) or default `subsidy_multiplier` to none; no more "Mail from ..." news.
4. **Town window.** Hide the Passengers and Mail rows and the *Cargo Graph* button (`town_gui.cpp`).
5. **Name the company** "\<Town\> Power" in `gtd_company`, in the scenarios and at company start.
6. **Version string.** `english.txt:2261` `STR_INTRO_VERSION :OpenGTD {REV}`; also `:547` "About 'OpenGTD'", and `:415` "OpenTTD credits".
7. **Survey.** Default `participate_survey` to "no" and never ask, or point `OTTD_SURVEY_URI` to nothing (`network/core/config.cpp:63`).
8. **Gate test commands that set `money = INT64_MAX/4`** (`grid_console.cpp:140,260,487,533,876`; `grid_carbon_console.cpp:111,195`) behind a `gtd_dev 1` switch or the cheat flag, and mark the game as cheated.
9. **Balance harness.** In `gtd_balance_report play`, stop expanding at a site whose connection failed and count only units whose bus has load (`grid_plant_console.cpp:703-750`). Rerun `balance_matrix.sh`.
10. **Stability overlay thresholds.** Don't colour yellow when the nadir is below 50 mHz, whatever the damping (`grid_gui.cpp`, the overlay colour function). A quiet morning ramp should stay green.
11. **Prices per MWh, not per 100 MWh,** in the overview (`STR_GRID_OVERVIEW_TARIFF`, market price), with pence shown.
12. **Plant picker number format.** Use `{CURRENCY_LONG}` consistently, with no "k" mixing.
13. **Tariff change applies at the next month** (store a pending tariff in the company state): closes the month-boundary opposition exploit.
14. **Fetch OpenSFX** in `tools/fetch_opengfx.sh` and play `SND_` effects on trip and collapse (existing OpenTTD sounds: breakdown or explosion).

---

## 4. Things that look broken

1. **Plants stranded on an isolated substation, invisible to the player; balance numbers wrong.**
   - `grid_sim.cpp:198-221` attaches a plant to the closest own substation within 6 tiles regardless of connectivity.
   - `long90`: substation 35798 (214,139) in island 1 (`GTD_PROBE_BUS tile=35798 island=1 gen=0`). 4 CCGT units there in 2005 (plants 5-8, output 0), 8 units (320 MW, about £6M at Low) by 2024. Connected capacity stays at 200 MW from 1997 to 2030; served load is capped at 200 MW (`GTD_HOUR ... thermal_out=200000 load=304818`), reliability 60 %, **no trip, no news**.
   - `long50`: substation 6010 (122,23) failed to connect in 1965, and units at 6267, 5755, 6011 and 5756 attach to it (the next own substation is about 13 tiles away): 120 MW stranded.
   - The `gtd_balance` player keeps building there and counts it in `firm_mw`, so BALANCE.md's long-run statements ("the script never reinforces lines, so grids beyond about 240 MW trip lines"; `ccgt_2000_15y`, `ccgt_2020`) may partly be this bug. Check the `GTD_BALANCE_EXPAND ... result=not connected` lines.
2. **No bankruptcy.** Money -£33M (`passive50`, 1979) and -£1.41bn (`long50`, 2026) with the game still running. OpenTTD single-player keeps the local company alive (`src/economy.cpp:615-616`); OpenGTD adds no failure condition.
3. **Money overflow in the status bar.** "£2,305,843,009,213,5..." after `gtd_showcase` and `gtd_planttest` (status bar of `wires_max_zoom.png`). These are test commands, but they are available in the single-player console and hand out INT64_MAX/4.
4. **Still wired to OpenTTD's online services.**
   - An opt-in survey prompt, in OpenTTD's name ("OpenTTD will transmit a survey"), that sends to `survey-participate.openttd.org` (`main_menu.png`, `network/core/config.cpp:63`).
   - Public servers register with `coordinator.openttd.org` (`:23`).
   - Online Content downloads OpenTTD content that doesn't apply to a grid-only game.
5. **The subsidy system still runs.** News ticker "Offer of subsidy expired: Mail from ..." in a game without transport (`subsidy_news_stats.png`).
6. **Towns never shrink.** In `passive50`, supplied towns still grow at 37-60 % reliability (2,629 to 5,343 inhabitants in 28 years, against 3x in 10 years for `auto_1950`). The penalty is visible in the growth rate, but bad service only slows growth (`grid_society.cpp:118-131`): no houses are abandoned, so neglect never shows on the map.
7. **Weak-region failure costs almost nothing.** 134 collapses per month cost about £3-5k per month against £1.32M cash (`a_weak`). The regulator fines at most 5 events (`GRID_REGULATOR_EVENT_FINE_MAX`, `grid_regulator.cpp:104`).
8. **Headless screenshot timing** (tooling). `screenshot` in a console script captures the state after the *whole* script ran: zoom and window changes later in the same script end up in earlier shots. This caused false first attempts here; use one `gtd_after_days` step per shot. Worth a note in `tools/make_manual_screenshots.sh`.

## Positives to keep

- The simulation core is careful and tested: a fixed-point DC flow against double references, a swing model against analytic periods, determinism and resume checks, 131 ctest and 111 headless checks.
- The historic fuel and carbon market, demand by era and CO2 targets give the 80-year arc real texture. Seen in `long90`: carbon grows from £0 to £1.41M per year and gas jumps in 2022 (fuel £0.63M to £4.27M). The arc just needs player decisions attached to it.
- The probe tool, phase-angle overlay and statistics window are genuinely good instruments for a learning game.
- The Story Book tutorial format works well (`tutorial_start.png`).
