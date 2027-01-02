# OpenGTD player manual

OpenGTD is a power grid tycoon built on OpenTTD 16.0. You run a power company: you take
over or build power stations, build substations, pylons, overhead lines and cables, add
hydro, nuclear, gas, wind, solar and storage, trade with the neighbouring grids, set your
electricity price and keep the frequency stable. You build **only the grid**: there are no
roads, railways, vehicles or stations to build. Towns and industries develop on their own,
and they grow faster when they receive reliable, affordable power.

This manual is also available in the game: main toolbar help menu > *Help & manuals* >
**OpenGTD manual**, and the **?** button on the Power Grid toolbar.

Contents

1. Quick start: the first 10 minutes
2. The Power Grid toolbar
3. Windows: structure, overview, statistics, route planner, town, industry, league tables
4. Overlays, phase angles and the Probe tool
5. How the grid works: substations, lines, flows and protection
6. Line types: light, standard, heavy, underground cable
7. Power stations: taking over and building your own
8. Interconnectors to the neighbouring grids
9. Demand over the decades: towns and industries
10. Economy: loan, tariff, fuel, maintenance, penalties
11. CO2, the carbon price and CO2 targets
12. The reliability regulator and the sandbox scores
13. Society: growth, ratings and public opposition
14. Weather, renewables and storage
15. Frequency and governors
16. Phase-shifting transformers
17. The route planner profiles
18. Scenarios and tutorials (with walkthroughs)
19. Strategy tips by era
20. Console commands useful to players
21. FAQ and troubleshooting

Prices of construction, maintenance and fuel are documented in
[ECONOMICS.md](ECONOMICS.md), the demand, CO2 and regulator tables in
[DEMAND.md](DEMAND.md); this manual gives the rules and the most important numbers. In the
game, holding Shift while you use a tool shows its cost estimate instead of building, and
the grid overview shows your current price per MWh (with pence: a 1950 tariff is about £1.50).

**Money amounts** in this manual and in ECONOMICS.md are 1950 prices at the *Medium*
construction cost setting, before inflation. The default setting (and the shipped tutorials
and scenarios) is *Low*: there every grid amount (construction, maintenance, fuel, tariff,
penalties, interconnectors) is 75% of the listed figure, e.g. a standard line costs £2,343
per tile instead of £3,125. The loan amounts are not affected.

---

## 1. Quick start: the first 10 minutes

The fastest way to learn is the tutorial: **Tutorials** on the main menu > *1. Your first
grid*. It walks you through the same steps as below with goals and Story Book pages.

**Main menu.** *New Game*, *Tutorials* (the three tutorials and the weak region challenge),
*Play Scenario*, *Play Heightmap* (a new game on real terrain; towns and power stations are
placed as in a new game), *Load Game*, *High Scores*; *Multiplayer*; *Game Options*, *Online
Content*, *Help*. OpenTTD's *Scenario Editor* is not offered: it cannot place a grid or a
company, and OpenGTD scenarios are savegames.

![The Power Grid toolbar, a substation window and the overview](img/toolbar.png)

1. **Find a town and a power station.** The Power Grid toolbar opens at game start. If
   you closed it, click the **Power grid** button (pylon icon) on the main toolbar.
   The map's power stations are the industries with the tall chimneys; they have no owner
   yet. Taking one over is the cheaper way to start (section 7).
2. **Build a substation near the town centre** (toolbar: *Substation*). A substation
   supplies every town whose centre is at most **12 tiles** away.
3. **Build a substation next to the power station.** The power station belongs to the
   company whose substation is closest to it within **6 tiles**. This substation buys the
   power station at its book value (about £750k for a new 40 MW station at the default *Low*
   costs), so take the loan first (*Finances*, *Borrow*).
4. **Connect the two substations.** Click *Line*, click the first substation, then click
   the land every few tiles: each click on empty land builds a pylon and strings a wire to
   it. A standard span is at most **10 tiles** long (other line types: section 6). End with
   a click on the other substation. Or use *Planner* and let the route planner place all
   pylons for you (section 17).
5. **Check the result.** Click a substation: it shows demand, served power, generation and
   the flow on each line. Open the town window: it now says who supplies the town.
6. **Set your price.** *Overview* > *Tariff +10%* / *Tariff -10%*.
7. **Watch your money.** Sales are booked every day; maintenance every month. You start
   with a loan of £100,000 and may borrow up to **£2,000,000** (section 10).

What to do next: connect more towns, take over or build more power stations, add storage
and renewables when they become available, and keep the reliability at 98% or more. On a
map without a power station, build your own (*Plant*, hotkey P, section 7).

## 2. The Power Grid toolbar

The main toolbar at the top of the screen shows only what a grid company needs (no trains,
vehicles or stations); the wide **Power grid** button in its middle opens this toolbar and
the overview.

| Button | What it does |
|---|---|
| **Pylon** (hotkey 1) | Builds a high voltage pylon. A pylon carries at most 4 line spans. |
| **Substation** (2) | Builds a substation: the node where towns, industries, power stations and plants connect. At most 8 spans. |
| **Line** (3) | Click a pylon or substation, then further pylons/substations. A click on empty land builds a pylon and connects it. A white rubber band shows the next span; red means it is longer than the selected line type allows. |
| **Cut** (4) | Removes one span: click both ends. |
| **Line type** (dropdown) | Selects the line type built by the line tool, the planner and *Rebuild*. Each entry shows capacity, price per tile and longest span: **Light line**, **Standard line**, **Heavy double circuit**, **Underground cable** (section 6). |
| **Rebuild** (9) | Rebuilds a span as the selected line type: click both ends. An upgrade costs the difference of the build prices; a change to a cheaper type costs a tenth of the old line's price. |
| **Wind** (5), **Solar** (6), **Battery** (7) | Build a wind turbine (6 MW), a solar farm (5 MW) or a battery (20 MW, 80 MWh). In free play they are available from 1980, 2000 and 2010. They connect to your closest substation within 6 tiles. |
| **Plant** (P) | Opens the *Power Stations* window (section 7): every technology with a picture, capacity, build cost, running cost per MWh, yearly O&M, levelised cost, CO2 and outage rate; the ones not yet invented are greyed with their first year. Click one, then click the site: the tile under the cursor turns red where the siting rules refuse the plant, and the window says why. |
| **Planner** (8) | Click two of your substations: the planner proposes three routes (section 17). |
| **Interconnector** (0) | Click one of your substations within 6 tiles of the map edge to build an interconnector to the neighbouring grid or raise its capacity (100, 250, 500 MW); Ctrl+click lowers it by one level, and lowering level 1 removes it (section 8). |
| **Probe** (I) | Click a substation, pylon, power plant or line to open a live window with phase angles, line flows, heating and frequency there (section 4). While the probe is active, hovering a line shows its flow and angle difference. |
| **Dynamite** (D) | Demolishes structures (their spans are removed with them). |
| **Overlay** (O) | Cycles what the map overlay shows: *Hidden*, *Wires*, *Loading*, *Stability*, *Phase angle* (section 4). |
| **Overview** (Shift+G, also a global hotkey) | Opens the grid overview window. |
| **Statistics** | Opens the grid statistics graphs (section 3). Also on the overview window. |
| **Contracts** | Opens the *Contracts and Events* window: offers to accept or decline, running contracts and their history (section 12, *Requests, contracts and events*). |
| **?** | Opens this manual. |

Clicking any of your grid structures on the map opens its **structure window**.

Construction near a town costs more when the town opposes you, and is refused when the
opposition is 60% or more (section 13). An underground cable span is the exception: nobody
sees it, so the town never refuses it and charges no surcharge for it (the pylons or
substations at its ends are still subject to the opposition rules).

## 3. Windows

### Structure window (click a substation, pylon or plant)

![Structure window of a substation](img/structure.png)

- *Demand / Served / Generation* of the substation in the last game hour.
- Towns it supplies with served and demanded MW and last month's reliability;
  industrial customers.
- Plants connected to it: power station output / capacity, fuel stock, **governor gain and
  delay**; your own plants with output, and for storage and hydro the stored energy;
  wind, solar and battery output.
- Each line: the other end, flow in MW, loading in percent, *TRIPPED* when open, the phase
  shift when a phase-shifting transformer is installed.
- The interconnector, if the substation has one: level, capacity, import or export and the
  market price (section 8).
- After a frequency event: the lowest frequency deviation and the damping ratio of the swing,
  or *unstable: the swing grew instead of dying out* if the area lost synchronism.
- Buttons: **Gain - / Gain +** (10 MW/Hz per click, 0-400), **Delay - / Delay +**
  (0.1 s per click, 0-3.0 s) tune the governors of every fuel burning, hydro and nuclear
  plant of yours on this substation (section 15). **PST line** selects a line of this
  structure, **Shift - / Shift +** change its phase shift by 20 mrad (section 16). The
  location button scrolls the map to the structure.

The structure window of a plant you built starts with a card: its picture, the figures of its
technology from the *Power Stations* window (build cost, running cost per MWh, yearly O&M,
levelised cost, CO2, outage rate) and its status now (output, stored energy, or a failed unit
or planned maintenance with the days left). Below it: output and capacity, fuel, efficiency and
fuel cost per MWh, minimum output, ramp rate, CO2 per MWh, governor and yearly
maintenance.

![Structure window of a nuclear plant built by the player](img/plant_nuclear.png)

### Grid overview (toolbar *Overview*)

![The grid overview](img/overview.png)

At the top, four sections show the key figures, coloured green (fine), orange (watch it) or
red (act now), each with a small line of its last 12 months. Click a section to open its page
of the statistics graph.

- **Supply**: **reliability** over the last 12 months (green from 99%, orange from 90%), the
  **spare** firm capacity (firm: all plants except wind and solar; green with 15% of the
  generation or more, orange from 5%) and the units out of service now (red for a failure,
  orange for planned maintenance). Line: the served share of the demand.
- **Money**: the **grid result** (electricity sales minus fuel, maintenance, penalties, carbon
  price and regulator) of last month and this month, and your cash. Line: the monthly result.
- **Environment**: **CO2** per MWh generated last month and over 12 months (green within the
  current target, red above it) and the target. Line: the monthly CO2 intensity.
- **Regulator**: the **regulator**'s last verdict, your **licence strikes** (out of 12, when
  the licence is revoked) and the supplied town with the **highest opposition** (green below
  30%, red from 60%, when it refuses construction). Line: the blackout minutes per customer.

Below them, the details in the same four groups:

- Substations, pylons, spans (total length, tripped), wind/solar/battery counts and your
  power stations (count and MW).
- Weather (wind and cloud percentage, storm hours left), the count of line trips, load
  shedding events and collapses, the last frequency event (lowest/highest deviation in mHz,
  damping ratio, or *unstable* when the swing grew).
- The tariff and the price of a MWh, energy sold this month and last month, the market
  price of the neighbouring grids now (with the fuel cost of a steam plant for comparison).
- The ledger: sales, fuel purchases, maintenance, blackout penalties, carbon price and
  regulator fines and bonuses, for this and last month.
- The demand per inhabitant this year compared with 1950 (section 9).
- CO2 this month and last month, your CO2 intensity over 12 months, the carbon price and
  the current CO2 target (section 11).
- The regulator's standard and last month's verdict, and your sandbox scores (section 12).
- *Tariff -10% / +10%* change your tariff (50% to 300%). *Statistics* opens the graphs.

### News and alerts

The grid has three news categories of its own. In *Settings > Advisors* each can be set to
*Off*, *Summarized* (ticker) or *Full* (newspaper, with its sound when *Sound > News
full* is on):

| Category | What is reported | Sound |
|---|---|---|
| **Grid faults** | Line trips, load shedding and collapses of your grid. The first day with faults after 30 quiet days is reported at once ("3 power lines near X tripped, at up to 162% load"). A grid that keeps failing gets one **fault report** at the end of the month with the month's trips, load shedding events and collapses, and where the worst one was. | breaker clunk |
| **Storms over your grid** | A storm that covers at least one of your lines. | wind |
| **Grid alerts** | A supplied town whose reliability fell below 99, 95, 90, 75 or 50% last month, with the likely reason: frequency events (add reserve or retune governors), line trips (reinforce the grid), or neither, which means the demand is above the generation or line capacity that reaches the town (for example a plant connected to a substation without a line to the towns). Several towns in one month share one item. A town is alerted again only after it recovered 2 points above the threshold. **Regulator warnings**: once a month, when the energy not supplied of the running month already goes beyond what is left of the regulator's yearly budget, or there were too many frequency events in 12 months (section 12). | bell |

Carbon price, CO2 targets, the regulator's verdicts, and the offers, results and forecasts of
requests and events (section 12) stay in the *Economy* category.

Subsidies do not exist in OpenGTD (there is no transport to subsidise), and the settings
pages and entries about vehicles, stations, signals, timetables, cargo distribution and AI
companies are not shown. They are still saved with the game, so savegames stay compatible.

### Grid statistics (toolbar or overview *Statistics*)

![Statistics window, CO2 page](img/stats_co2.png)

Graphs of the last months, for one company or for the **whole map** (dropdown at the top).
The second dropdown selects the page; click a legend entry to hide or show that line.

| Page | Lines |
|---|---|
| Energy per month | Thermal (all fuel burning plants, hydro and nuclear), Wind, Solar, Battery (batteries and pumped hydro, net), Demand, Served (MWh) |
| Reliability | Demand served (%) |
| Frequency nadir | Lowest frequency deviation of the month (mHz) |
| Income and costs | Income, Costs, Profit |
| Supplied towns | Population, Houses |
| CO2 emissions | CO2 (t), and *CO2 at target intensity*: what your generation would emit at the current CO2 target (only while a target is announced) |
| Customer minutes lost | Customer minutes lost per customer in the month (energy not supplied, excused N-1 shedding not counted) |

### Route planner (toolbar *Planner*, then two substations)

![Route planner: three options drawn on the map](img/planner.png)

Lists three options with cost, length, pylons, opposition and houses nearby, and draws them
on the map: **cheap** (red), **balanced** (yellow), **accepted** (green). *Build ...* builds
the chosen route with the selected line type. See section 17.

### Town window

![Town window with the electricity section](img/town.png)

OpenGTD adds an *Electricity* section:
- who supplies the town, served and demanded MW (or "not supplied" and the peak demand);
- last month's reliability and blackout hours;
- whether the power supply makes the town grow faster or slower, and by how much;
- the **public opposition** to power infrastructure, "(refuses new construction)" from 60%,
  and its causes: pylons nearby, pollution, blackouts, high price.

### Industry window

Every industry window has an *Electricity* section (section 9): the supplying company and
the demand in MW (or "not connected", with the 6 tile rule and the demand it would have),
the share of power served last month, and the **production from power supply** in percent
of normal with its trend (rising 2.5% per month, steady, falling 2% or 0.5% per month).

### Story Book, Goals and league tables

Tutorials explain every step on a Story Book page (main toolbar: Story Book) with buttons
that scroll the map to the town or power station, and list the current step in the Goals
window. The CO2 targets (section 11) also appear as goals. The league table menu lists
three tables, "Power companies: company value", "... reliability" and "... town growth"
(section 12).

## 4. Overlays

The *Overlay* button cycles through:

- **Hidden**: no wires (structures are still on the map).
- **Wires**: all lines with every conductor (section 6): grey conductors on lattice pylons,
  dark conductors on wooden poles, cables as a dashed orange trace on the ground; tripped
  lines dashed red.
- **Loading**: each line coloured by its loading: green below 50%, yellow below 80%, orange
  below 100%, red at 100% or more. Tripped lines are dashed red.
- **Stability**: after a frequency event (section 15) every substation and junction of the
  affected island gets a square. Green: well damped. Yellow: damping below 15%. Orange:
  damping below 5% or a frequency dip of more than 0.5 Hz. Red: the island lost
  synchronism. The bigger the square, the bigger the angle swing at that node.
- **Phase angle**: see below.

![Loading overlay](img/loading.png)

![Stability overlay in the stability tutorial after a collapse: the red square at the town substation](img/stability.png)

### Phase angle overlay and the Probe tool

Every node of an AC grid has a **voltage phase angle**. Power flows from nodes with a
higher angle to nodes with a lower angle. The flow on a line is its susceptance (which
falls with the length of the line) times the angle difference across it. A large angle
difference across a line or a region therefore means that the line is heavily stressed: it
is close to its rating and, after a disturbance, closer to losing synchronism. A long line
needs a larger angle difference than a short one to carry the same power; heavy lines and
cables have a lower reactance and need less (section 6).

Angles are measured from the **reference bus** of each island (its largest generator),
which is at 0°.

**Phase angle overlay** (*Overlay* until it reads *Phase angle*):
- Every substation and junction gets a square coloured by its angle. Green is within 2° of
  the reference. Yellow, orange and red are higher (ahead of the reference, typically near
  generation). Light blue, blue and dark blue are lower (behind it, typically at the far
  end of long lines to big towns).
- At normal zoom or closer, the angle is written next to the square. The reference bus is
  labelled "0° ref".
- A white arrow in the middle of every line points in the direction of the flow.

**Probe tool** (*Probe*, hotkey I): click any of these:
- a substation or junction pylon: that bus
- a power station or your own plant: the bus it feeds
- a pass-through pylon or a line: the line between two buses

The window updates every game hour. For a bus it shows:
- the island, its number of buses and its reference bus
- the phase angle
- demand, served load and generation at the bus and in the whole island
- whether the island is in a **blackout**, short of generation (load is shed to keep 50 Hz)
  or balanced at 50 Hz
- the last frequency disturbance at this bus (the lowest frequency deviation, the angle
  swing and the damping)
- every connected line: the far end, the length, the **angle difference** (angle here
  minus angle there), the flow in MW (*out* or *in*), its share of the line's limit (which
  depends on the line type), the conductor **heating** (100% is the steady heating at the
  limit; the line trips at 115%) and any phase shifter

For a line it shows both ends, the length in tiles and km, the susceptance and the angles.
A short explanation at the bottom of the window says how to read it.

![Probe window at a town bus, with the phase angle overlay label next to the bus](img/probe.png)

![Phase angle overlay: arrows show the direction of flow on every line](img/phase_angle.png)

Console: `gtd_probe <tile>` prints the same data, and `gtd_probe all` prints every bus,
line and island.

## 5. How the grid works

- **Buses.** Substations, and pylons where more than two lines meet, are nodes. A chain of
  pylons with two spans each is one electrical branch. Its reactance is the sum of the
  reactances of its spans (which grow with their length and depend on the line type), and
  its rating is the lowest rating of its spans.
- **Connections.** A town is supplied by the closest substation (of *any* company) within 12
  tiles of its centre. Other industries within 6 tiles of one of your substations are
  customers too (section 9). Map power stations connect to a substation within 6 tiles of
  the industry; your own plants, wind, solar and storage to one of your substations within
  6 tiles. A substation whose lines lead to a customer (a town, an industry or an
  interconnector) is preferred over a closer one without; if no substation in range leads
  to a customer, the plant joins the closest and is **stranded**: it produces nothing and
  its window, the probe and the overview say so in red. Connect that substation to your grid.
- **Demand** in 1950 is 10 kW per inhabitant at the evening peak and follows a daily curve
  (lowest at night, highest at 18:00). It grows and changes shape over the decades
  (section 9).
- **Every game hour** (24 per day) the grid finds its islands (parts connected by lines in
  service), dispatches the plants of each island in merit order (section 7) with its
  interconnectors (section 8), and computes the flow on every line (DC power flow). If
  generation is short, every customer in the island gets the same share; an hour in which
  a town gets less than 90% of its demand is a **blackout hour**.
- **Line rating** depends on the line type: light 50 MW, standard 200 MW, heavy 1,500 MW,
  cable 260 MW (section 6).
- **Line losses.** Current heats the conductors: a line loses its resistance times the
  square of the current, so losses grow with the square of the flow and with the length,
  and fall with the square of the voltage. The plants generate the losses on top of the
  demand (you pay their fuel, you sell nothing for them). 200 MW over 45 tiles of standard
  line loses about 2 %; 40 MW over 10 tiles of light line about 3 %; a heavy line hardly
  anything. The probe shows the losses of a line and an island; the overview shows last
  month's losses.
  - Above **150%** a line trips at once. The flows are recomputed; other lines may now be
    overloaded and trip too (a **cascade**).
  - A sustained overload heats the conductor; it trips when the heating reaches 115%,
    which happens when the loading stays above about 107% for some hours.
  - Tripped lines **reclose automatically after 6 hours**. Lines faulted by a storm reclose
    after 8 hours.
  - Trips of your lines are reported in the news: the first day with trips after a quiet
    month at once, later trips in a monthly fault report (section 3, *News and alerts*).

## 6. Line types

Choose the type in the *Line type* dropdown of the toolbar before you use *Line*, *Planner*
or *Rebuild*.

![Every line type around a town: light lines on wooden poles, standard lattice pylons, a heavy double circuit line into a substation and a cable (dashed trace) from a sealing end to a substation](img/linetypes.png)

Each type has its own pylons and three-phase conductors (three per circuit, each sagging
from its own insulator):

- **Light line** (distribution, 11-33 kV): short wooden poles with one crossarm, three thin
  dark conductors side by side.
- **Standard line** (66-132 kV): single circuit steel lattice pylons with one wide crossarm
  (the middle phase hangs in the window of the head) and an earth wire on the peak.
- **Heavy double circuit** (275-400 kV): tall, wide lattice pylons with three crossarms on
  each side, two circuits of three twin-bundle conductors and an earth wire on top.
- **Underground cable**: no pylons; a cable leaves an overhead line or a substation at a
  sealing end (a frame with three terminals) and its route shows as a dashed trace on the
  ground while the overlay shows wires. Pylons where only cables meet are joint bays with a
  marker post.

Where spans of different types meet, the pylon is the heaviest type and the lighter line hangs
from it. Lines end at substations on a steel gantry facing the line. Zoomed out, the pylons
become silhouettes and each span is drawn with fewer conductors, and far out with one line.

![Close up: a standard line (right) meets a heavy double circuit line (left) at a heavy pylon; the heavy line ends at a substation gantry](img/linetypes_closeup.png)

| | Light line | Standard line | Heavy double circuit | Underground cable |
|---|---|---|---|---|
| Voltage class | 33 kV | 132 kV | 400 kV | 132 kV |
| Capacity (rating) | 50 MW | 200 MW | 1,500 MW | 260 MW |
| Reactance per tile | 4 × standard | 1 | 0.15 × standard | 0.35 × standard |
| Losses at the same flow | 36 × standard | 1 | 0.014 × standard | 0.38 × standard |
| Build price per tile | 0.4 × standard | 1 (£3,125 in 1950) | 4 × standard | 6.4 × standard |
| Maintenance per tile | 0.4 × standard | 1 | 4 × standard | 3 × standard |
| Opposition of its pylons | half (2% per pylon) | 4% per pylon | 1.8 × (7.2% per pylon) | none |
| Storm fault chance per hour | about 1 in 29 | 1 in 40 | about 1 in 67 | never |
| Longest span | 8 tiles | 10 tiles | 10 tiles | 6 tiles |
| Look | wooden poles, 3 conductors | lattice pylons, 3 conductors + earth wire | tall lattice pylons, 6 bundled conductors + earth wire | sealing ends, buried trace |

- **Light lines** (33 kV) are the cheapest per tile and barely noticed: good for small
  towns and short feeders. Per MW they are the dearest, their losses are high over distance
  and their high reactance means that in a meshed grid they take little of the flow.
- **Heavy double circuits** (400 kV) cost 4 times a standard line per tile but carry 7.5
  times as much with almost no losses: the cheapest per MW only when you use their capacity
  (more than two standard lines' worth), for trunks from big plants, between regions and to
  interconnectors. Their low reactance draws power onto them. Their tall pylons raise
  opposition near towns (building near a town costs more and counts as a more visible
  structure).
- **Underground cables** are expensive, never seen and storms cannot reach them. A cable
  span needs no consent of the town and adds no lasting opposition (a pylon with only
  cables counts 0%), but new pylons and substations for it near a town that refuses
  construction are still refused. A continuous cable run between two substations or
  junctions may be at most **40 tiles** long (charging current).
- A pylon counts for the opposition with the most visible line hanging on it.
- **Rebuild** (hotkey 9) changes the type of an existing span: click both ends. Upgrading
  costs the difference of the build prices (plus the opposition surcharge, and a town that
  refuses construction refuses a more visible line too); changing to a cheaper type costs a
  tenth of the old line's price. The rebuilt line starts cool.
- Line types can be mixed: a branch gets the sum of the reactances of its spans and the
  lowest rating of them.

## 7. Power stations

### Taking over a map power station (the cheaper start)

The map's power station industries still work: the company whose substation is closest to
one within 6 tiles runs it; if another company builds a substation closer to it, that
company takes it over. The substation that first reaches a power station nobody runs
**buys it at its book value**: half the price of a new coal plant of the same capacity when
the station is new, written off over 40 years down to a quarter of that (a new 40 MW station
costs £1M at medium construction costs, £750k at *Low*). The price is part of the
substation's cost (the cost preview shows it); a second substation near a station that is
already run buys nothing, and giving a station up refunds nothing. Per MW this is still about
half the price of your own plant, so it remains the cheaper start (the worked example in
[ECONOMICS.md](ECONOMICS.md) costs about £1.2M). A map
power station has 40 MW per 16 production levels, burns coal (or local oil), pays a fixed
maintenance per MW and has a governor of 30 MW/Hz and 0.2 s. A power station with a coal
mine or oil well within 24 tiles pays 60% of the market price for that fuel.

### Building your own (*Plant*, hotkey P)

A game needs no map power station: you can build and own your generation. *Plant* opens the
*Power Stations* window: click a technology, then the site (closing the window ends the tool).
Each row shows the plant as it looks on the map, its capacity, build cost, running cost per MWh
(fuel, carbon price and variable maintenance at today's market prices), fixed maintenance per
year, **levelised cost** per MWh, CO2 per MWh and forced outage rate; technologies not yet
invented are greyed with their first year. The panel on the right explains the selected one:
the running cost split into fuel, carbon and maintenance, the cheaper local fuel near a mine or
well, outages and planned maintenance, the siting rules and the assumptions of the levelised
cost. While you place a plant, the tile under the cursor turns red where its siting rules
refuse it (water, river, height, nearby towns), and the bottom line of the window says why.

The **levelised cost** is the average cost of one MWh over the plant's life: the build cost
repaid at your loan interest over 25 years, plus the fixed maintenance, spread over the energy
of a typical year, plus the running cost. The typical year assumes a load factor: coal 70%,
combined cycle 60%, oil 30%, open cycle gas 10% (peaks), hydro 50% (its daily water), nuclear
88% (its availability), wind 20.5% and solar 16%. Compare it with the tariff per MWh: a plant
that runs less than assumed costs more per MWh. Storage shows its cost per MWh released at one
cycle a day instead (the charging energy comes on top). Costs per MWh are shown with pence,
because a game that starts in 1950 counts in 1950 pounds (section 10).

![Player-built plants on a 2020 map: coal, oil, gas, hydro, nuclear, pumped hydro, wind, solar and a battery between a river and a lake](img/plants.png)

![The Power Stations window in 2020: every technology with its picture and costs, the details of the combined cycle gas plant on the right](img/plant_picker.png)

| Technology | MW | From | Fuel, efficiency | CO2 kg/MWh | Ramp per hour | Minimum output | Site | Build price (1950 £) |
|---|---|---|---|---|---|---|---|---|
| Coal | 30 | always | coal, up to 36% | 950 | 50% | none (*) | water within 4 tiles (cooling) | £1,500,000 |
| Oil | 20 | always | oil, up to 33% | 800 | 80% | none (*) | water within 4 tiles | £800,000 |
| Gas turbine (open cycle) | 25 | 1955 | gas, 30% | 650 | 100% | - | anywhere (air cooled) | £500,000 |
| Combined cycle gas | 40 | 1990 | gas, 52% | 380 | 70% | none (*) | water within 4 tiles | £1,000,000 |
| Hydro (reservoir) | 20 | always | water, 12 full-power hours per day | 0 | 100% | 20% (minimum flow) | river within 2 tiles and a height difference of 2 levels within 3 tiles | £1,500,000 |
| Nuclear | 150 | 1960 | uranium, 33% | 0 | 10% | 70% (see below) | water within 3 tiles; not near towns (below) | £22,500,000 |
| Pumped hydro storage | 40 (320 MWh) | 1930 | stores energy, 75% round trip | 0 | - | - | water within 3 tiles and a height difference of 3 levels within 4 tiles | £2,000,000 |
| Wind turbine | 6 | 1980 | wind | 0 | - | - | anywhere | £210,000 (**) |
| Solar farm | 5 | 2000 | sun | 0 | - | - | anywhere | £87,500 (**) |
| Battery | 20 (80 MWh) | 2010 | stores energy, 90% round trip | 0 | - | - | anywhere | £600,000 (**) |

- (*) Coal, oil and combined cycle plants have no minimum output (the structure window shows
  0%): only nuclear and hydro have a floor. They are limited by their ramp rate instead.
- (**) Wind, solar and batteries cost these 2020s prices from 2023. Earlier they cost more
  (learning curve, free play only): wind 4 times in 1980, 2 times in 1990, 1.5 times in 2000,
  1.2 times in 2010; solar 8 times until 2000, 4 times in 2010, 1.6 times in 2015, 1.1 times
  in 2020; batteries 4 times until 2010, 2 times in 2015, 1.2 times in 2020 (interpolated by
  year). The *Power Stations* window shows the price of the current year.
- Prices are at the start of a 1950 game with medium construction costs, before inflation
  (full table with maintenance: [ECONOMICS.md](ECONOMICS.md)). Water is sea, lake, river or
  canal.
- **Unlock years** apply in free play. The tutorials and the weak region have everything.
- **Coal and oil efficiency** is that of the average new steam plant of the year (25% in
  1950, 39% from 2020), capped at 36% and 33%.
- **Opposition.** Plants near a town add to its opposition like pylons (section 13): wind
  turbine 6%, coal and oil 4%, gas 3%, hydro and pumped hydro 2%, battery 1%, solar and
  nuclear none. Fuel burning plants also pollute nearby towns while they run. **Nuclear**
  plants face strong opposition instead: inside a town's concern radius they are always
  refused; up to twice that distance they are refused when the town already opposes you by
  25% or more, and cost more otherwise.
- **Governor.** Your fuel burning, hydro and nuclear plants start with a governor gain of
  30 MW/Hz per 80 MW of capacity (at least 5 MW/Hz) and 0.2 s delay; tune it in the window
  of their substation (section 15).
- **Maintenance.** Each plant costs a fixed amount per MW and year (charged monthly as
  infrastructure), plus a small amount per MWh generated for fuel burning plants.

### Failures and maintenance (outages)

Fuel burning, hydro and nuclear units fail now and then and must be repaired (forced
outages), and they need yearly maintenance:

| Technology | Forced outage rate | Mean repair | Maintenance per year |
|---|---|---|---|
| Coal, map power station (per 40 MW unit) | 4% | 3 days | 14 days |
| Oil | 4% | 2 days | 10 days |
| Gas turbine (open cycle) | 3% | 1 day | 5 days |
| Combined cycle gas | 3% | 3 days | 10 days |
| Hydro | 2% | 2 days | 7 days |
| Nuclear | 4% | 7 days | 28 days (refuelling) |

- A unit can only fail while it runs; a coal unit running all year fails about five times. A
  map power station loses one 40 MW unit and keeps running with the others; your own plant
  is one unit. The news tells you ("Generating unit near ... failed"), the plant window shows
  the repair time, the overview the MW out of service.
- A failure is also a **frequency disturbance** (section 15): the rest of the island's
  machines must pick up the lost output within seconds.
- **N-1.** If your largest unit can fail, your grid should still cover the peak without it.
  With one plant, every failure is a blackout of days.
- **Maintenance** happens by itself in the low-demand season (spring and summer in a
  temperate climate), one plant per island at a time, and only when the rest of the
  island's plants and interconnectors cover today's peak with 10% to spare. A plant that gets
  no window for a whole year is **overdue** (red line in its window) and fails twice as often:
  spare capacity pays even when nothing fails.

### Dispatch and merit order

Every hour each island runs:

1. the **must-run** part: nuclear 70% of its capacity, hydro minimum flow 20%, and plants
   that can only ramp down at their ramp rate. It is dispatched before wind and solar, so
   renewables are curtailed first;
2. **wind and solar**;
3. the **fuel burning plants in merit order**, cheapest first by fuel cost plus carbon price
   per MWh (plants of equal cost share), and the interconnector at the market price (section 8);
4. **hydro above its minimum flow and storage**: after the fuel burning plants outside the
   peak, before them in the evening peak (17:00-21:00). In the peak, the cheapest slow
   plants (those with a ramp limit) stay on first and storage shaves the peak above them.

The merit order follows the fuel market, which changes by year (see the fuel tables in
[ECONOMICS.md](ECONOMICS.md)): nuclear is always the cheapest fuel; coal is usually next
until 1990, after which combined cycle gas is usually cheaper than coal (except around 2015
and from 2022, when gas is dear); gas turbines and oil are the dearest, oil by far after the
oil shocks of the 1970s. A plant near a coal mine or oil well gets its fuel 40% cheaper and
moves up. The structure window of each plant shows its current fuel cost per MWh. From
2005 the **carbon price counts in the merit order** (fuel plus carbon price times the CO2 of
the technology, section 11), so coal falls behind gas as the carbon price rises.

- **Ramps.** Plants ramp up and down by at most their ramp rate per hour (nuclear 10%, coal
  50%, combined cycle 70%, oil 80%, gas turbine and hydro 100%), so a cold coal plant needs
  two hours to full output: start it before the peak. Map power stations have no ramp limit.
- **Hydro** has water for 12 full-power hours per day (240 MWh); the reservoir refills at
  midnight. It is used where it saves the most: in the evening peak.
- **Storage** (pumped hydro, batteries) charges from surplus must-run and renewable output,
  and at night (00:00 to 06:00) from the spare capacity of the cheapest fuel burning plants;
  it discharges in the evening peak and whenever the island is short. Pumped hydro keeps
  75% of the energy, batteries 90%.
- Must-run output that nobody needs (no load, storage or export left for it, after the
  renewables are curtailed) is reduced below its minimum.

## 8. Interconnectors

![Substation window with an interconnector importing from the neighbouring grid](img/interconnector.png)

An interconnector is a tie to the grid of the neighbouring country beyond the map edge.

- **Build it** with *Interconnector* (hotkey 0): click one of your substations within **6
  tiles of the map edge**. Each click raises its level: **100, 250, 500 MW** (at medium
  construction costs, before inflation: £3,200 per MW, i.e. £320,000 for the first level,
  £480,000 more for the second, £800,000 more for the third; maintenance 2% of that a year). Ctrl+click lowers it; lowering costs a tenth of the
  price of the removed level, and lowering level 1 removes it. It is removed with its
  substation. There is no unlock year.
- **Market price.** The neighbouring grids sell and buy at a market price that follows the
  fuel cost of an average coal plant of the year: cheap at night (below the coal cost) and
  dear in the evening peak (above it), dearer in winter, with a yearly and a daily
  variation. The overview shows the market price now; the substation window shows the flow
  and the price paid (import, with the scarcity factor below) or earned (export) in the last
  hour.
- **Import.** In the merit order the import comes before every fuel burning plant dearer
  than the market, and whatever is still missing is imported rather than shed.
- **Export.** When not importing, the interconnector exports renewable and must-run surplus
  that no storage takes, then spare capacity of plants cheaper than the market.
- **Import price.** The neighbouring grids sell a small share of your island's demand at the
  market price, but charge more when they carry a large share of it: up to 20% of the demand
  at the market price, 40% at 1.25 times, 60% at 1.7 times, 80% at 2.3 times and everything at
  3 times the market price. A grid without its own plants therefore pays more for its energy
  than it sells it for before 2005; an interconnector pays off as a top-up, a reserve and an
  outlet for surplus. The merit order still places the import at the market price.
- **Money.** Imports are booked as fuel, exports as sales. Maintenance is £500 per level and
  month (before inflation), and the neighbouring grid charges a **capacity fee** of £20,000 per
  MW and year in 2020s pounds (£500 per MW and year in 1950 at medium costs: £50,000 a year
  for level 1), used or not.
- **Frequency support.** After a disturbance the neighbouring grid acts as a big, stiff
  machine with a fast governor, limited to the capacity of the link. An island with an
  interconnector rides through faults much better (section 15).
- Several interconnectors in one island share the trade in proportion to their capacity.

## 9. Demand over the decades

Towns' demand per inhabitant grows and changes shape over time; the full model and its
tables are in [DEMAND.md](DEMAND.md). In short:

- **1950s**: 10 kW per inhabitant at the 18:00 evening peak, lighting and basics; the night
  is about half the peak.
- **1960s to 1980s**: appliances and electric heating (winter peaks, high night load from
  storage heaters); from the 1970s air conditioning (summer afternoons).
- **From 1990**: efficient lighting lowers the basic load; air conditioning grows.
- **From 2010**: electric vehicles (charging in the evening and overnight) and heat pumps
  (winter). The evening peak moves later.
- A January peak per inhabitant is about 2.4 times 1950 in 2020 and about 3 times in 2050.
- The climate matters: sub-arctic maps heat more in winter, sub-tropical maps cool more in
  summer.

The overview shows this year's peak and daily average per inhabitant compared with 1950.
Console: `gtd_demand <year> <month>` prints the curve of any month.

**Industries.** Every industry except power stations is a customer of the closest of your
substations within **6 tiles**. Its demand depends on the industry type (1 to 12 MW at the
default production in 1950, e.g. coal mine 4 MW, steel mill 12 MW, factory 6 MW, farm 1 MW),
its production level, the era and its **power factor**. The power factor starts at 100% and
changes every month:

| Supply last month | Power factor |
|---|---|
| at least 98% served | +2.5 points (up to 200%) |
| 80% to 98% served | unchanged |
| connected, less than 80% served | -2 points (down to 50%) |
| not connected | -0.5 points (down to 50%) |

It multiplies both the industry's production and its demand: a well supplied industry
produces more and asks for more power. The industry window shows the supplier, demand,
share served, power factor and trend (section 3).

## 10. Economy

Prices are **historic**: the game starts in 1950 and every price is a 2020s figure
scaled back to 1950 pounds. From then on, the game's inflation applies. Exact amounts are in
[ECONOMICS.md](ECONOMICS.md).

**Loan.** A new company starts with £100,000 borrowed. The default maximum initial loan is
**£2,000,000** (OpenTTD's usual £300,000 cannot pay for a power station), at the default 2%
interest. A 30 MW coal plant with substations and line costs about £1.65M; taking over a map
power station costs its book value plus the substations and the line (section 7). The
shipped scenarios start with the maximum loan as cash.

**Bankruptcy ends the game.** If your cash minus your loan stays below minus the maximum
loan, OpenTTD warns after 4 months ("in trouble"); after 10 months the regulator **revokes
your supply licence**: a news item and the **Game over** window. In single
player you can keep watching, but the company can no longer build, change its tariff or its
interconnectors. In multiplayer the company is removed like a bankrupt OpenTTD company.

**Game over and end of game.** The *Game over* window (the game pauses) shows why the licence
was revoked (unreliable supply or insolvency), the real date, and your last 12 months:
reliability, frequency events and unit failures, the towns you supply and their inhabitants,
the most opposed town, sales and running costs, cash, loan and company value, and CO2. Then
your **score** (0-1000) and the high score table. Its buttons: *Keep watching the map*, *Load
game*, *Main menu*. When the game reaches its end year (*Game Options*, default 2050) with
your licence intact, the *End of the game* window shows the same summary and score and you
can continue playing.

![Game over after the licence was revoked for unreliable supply](img/round2/gameover_unreliable.png)

The score: reliability over 12 months (up to 400 points, from 90% to 100%), supplied
population (up to 300, square root up to 100,000 inhabitants), company value (up to 200, at ten
times the maximum loan) and clean generation (up to 100, none at 1 t CO2 per MWh or more). A
revoked licence halves it. The titles go from *Apprentice Lineworker* to *Grid Tycoon of the
Century*. *High Scores* on the main menu (and the graph menu of the toolbar) shows the table.

Grid money appears in the normal company finances:
- *Electricity Sales* (revenue, including interconnector exports)
- *Fuel* (including interconnector imports)
- *Blackout Penalties*
- *Carbon Price* (section 11)
- *Regulator* (fines and bonuses, section 12)
- *Infrastructure* (maintenance)
- *Construction*

The grid overview ledger shows the same amounts in detail.

- **Sales**: every MWh served earns the standard price times your tariff. Booked daily.
- **Tariff**: 50% to 300% in steps of 10% (*Overview*). Sales use the new tariff at once.
  **Customers respond to the price**: at 125% they buy 93% of their normal demand, at 150%
  85%, 200% 68%, 250% 52%, 300% 40% (and 115% at 50%); the overview shows the share. So the
  revenue peaks at about twice the standard price, and a high tariff also slows town growth,
  builds up price opposition (section 13) and, above the regulator's **price cap**, is clawed
  back (section 12). Public opposition, growth and the price cap judge the **average tariff of
  the month** (sampled daily), so lowering the price only around the first of the month hides
  nothing. A high average tariff over ten years also lowers your price cap at the next
  licence review (section 12).
- **Tariff projection**: before you press a tariff button, the overview shows for the current
  tariff and one step down and up, from last month's sales: the share of the demand customers
  buy, the monthly sales (and the clawback above the cap), the margin after fuel and carbon,
  how fast reliably supplied towns grow, and the level the price opposition moves to.
- **Fuel**: fuel burning plants burn coal, oil, gas or uranium. Fuel already delivered to a
  map power station is used first; the rest is bought on the market automatically. You
  never transport fuel yourself. Market prices follow history (for example the oil shocks
  of the 1970s and the gas price spike of 2022), and steam plants become more efficient
  over the years. A plant with a coal mine or oil well within 24 tiles pays only 60% of the
  market price for that fuel.
- **Maintenance**: every month, a yearly share of the build price for every pylon,
  substation, line tile (by line type), wind turbine, solar farm, battery and phase shifter
  (1.5 to 3% a year), 2% a year of the price of each interconnector, and the fixed maintenance per
  MW of every power station you run, plus a little per MWh generated.
- **Blackout penalties**: for every MWh a town you supply does not receive, you pay a
  compensation of about 2.7 times the standard price. Compensation is owed once the town's
  substation is connected to generation, or if the town already had power earlier in the
  month. A substation built before its line therefore costs nothing until it is connected.
- **Construction** costs more near towns with public opposition (section 13).
  Demolishing a structure or cutting a line costs a tenth of its construction price.

## 11. CO2, the carbon price and CO2 targets

Details and tables: [DEMAND.md](DEMAND.md), section 3.

- **CO2.** Every MWh generated adds the direct CO2 of its technology: coal and map power
  stations 950 kg, oil 800 kg, gas turbine 650 kg, combined cycle 380 kg; nuclear, hydro,
  wind, solar and storage none. Your **CO2 intensity** is the CO2 of the last 12 months
  divided by your generation (storage not counted). The overview shows CO2 this and last
  month and the intensity; the statistics window has a *CO2 emissions* page.
- **Carbon price.** From **January 2005** you pay for every tonne of CO2 (ledger "Carbon
  price", news when it starts). The price is set relative to the standard price of one MWh:
  20% in 2005, down to 4% in 2007, then 8% (2012), 20% (2018), 56% (2022), 80% (2030),
  104% (2040) and 128% (2050), interpolated by month. In 2030 a coal plant therefore pays
  about 76% of the standard price of its electricity again as carbon price.
- **CO2 targets.** Governments announce targets (news and a goal in the Goals window with
  your current intensity as progress):

  | Announced | Checked in January | Intensity over the 12 months before |
  |---|---|---|
  | 1990 | 2005 | below 800 kg/MWh |
  | 2005 | 2020 | below 550 kg/MWh |
  | 2020 | 2035 | below 250 kg/MWh |
  | 2035 | 2050 | below 50 kg/MWh |

  At the deadline the goal is completed or marked missed, with a news item. A missed target
  costs no money; the carbon price is what makes CO2 expensive. A game started after a
  deadline skips that target.

## 12. The reliability regulator and the sandbox scores

Details: [DEMAND.md](DEMAND.md), sections 4 and 5.

Every month the regulator looks at each company that supplies towns, over the **last 12
months** (a rolling window; a young company's months are scaled up to a year):

- **Energy not supplied**: the energy your supplied towns did not get (the energy you
  compensate them for), expressed as **customer minutes lost** per customer and year (like
  SAIDI: 1 minute is 1/525,600 of the year's demand).
- **Frequency events**: under-frequency load shedding events and collapses of your grid.

**N-1 is excused.** When a single generating unit fails and the rest of your island still
serves the whole load, but the frequency dip sheds some load for an hour, the regulator
excuses that event and its energy: your reserve did its job. The overview shows what was
excused last month.

| From | Customer minutes lost per customer and year | Frequency events in 12 months | Price cap |
|---|---|---|---|
| 1950 | 1,440 | 12 | 150% |
| 1970 | 600 | 8 | 145% |
| 1990 | 240 | 4 | 140% |
| 2010 | 90 | 2 | 135% |
| 2030 | 60 | 1 | 130% |

The minutes are interpolated between the years; the events and the cap change at the years.
The minutes are a **yearly budget** of energy not supplied:

- energy not supplied within what is left of the budget costs nothing extra (beyond the
  compensation to the towns);
- energy not supplied **beyond** the budget is fined at 2 times the compensation per MWh (a
  share of the value of lost load), at most 50% of the month's revenue;
- with more frequency events in 12 months than allowed, all energy not supplied in the month
  is fined;
- a month without any energy not supplied earns a **bonus** of up to 3% of its revenue, in
  proportion to the budget left unused.

So one outage does not make a year of fines: a grid with reserve (N-1) keeps its budget and
earns the bonus most months, a grid without reserve uses up its budget with the first long
outage and pays for the rest.

**Capacity payment (from 1990).** The system operator pays for firm reserve, as the capacity
market does: every month you get the capacity price (£60,000 per MW and year in 2020s
pounds, with inflation) for your firm capacity above the year's peak demand of the towns and
industries you supply, up to the larger of your largest unit and 20% of the peak. Firm
capacity is your fuel-burning plants, hydro and batteries that reach a customer (not wind,
solar or interconnectors). The payment is booked as *Regulator* and shown in the overview.

**Price cap.** The regulator limits the average tariff of a month (table above). Revenue above
the cap (the energy served times the standard price times the excess) is clawed back with a
20% surcharge. A news item announces the clawback when it starts or the cap changes, then at
most once a quarter while it lasts.

**Licence review.** In January of every year ending in 0 the regulator reviews your licence.
If your average tariff since the last review (at least 24 months) was above 110%, your price
cap is cut by half the excess (at most 30 points) until the next review: at 150% for ten
years the cap falls by 20 points. The overview shows the average so far and the date of the
next review.

**Supply licence.** A month in which your grid serves less than 80% of its demand counts
against your licence; a better month clears one such month. At 6 the regulator warns you; at
12 it **revokes the licence** and your game ends as described in section 10 (game over). A
company whose grid serves nothing yet (a town substation waiting for its plant) is not
judged. The overview shows the price cap and the licence state.

The net amount is booked as *Regulator*. A news item tells you when the verdict changes and
when new standards apply; the regulator warns during a month that already goes beyond the
budget. The overview shows the standard and the verdict over the last 12 months; the
statistics window has the page *Customer minutes lost*.

**Sandbox scores.** The overview and three league tables (updated monthly) compare the
companies: **company value** (OpenTTD's company value), **reliability** (share of the demand
served over the last 12 months) and **town growth** (growth of the population of the towns
you supply over the last 12 months).

### Requests, contracts and events

Once your grid supplies a town, you get an **offer** every 3 to 6 months (the first after 4 to
6 months; a grid supplying several towns a little more often). A news item announces it; the
**Contracts** button of the grid toolbar opens the *Contracts and Events* window, where you
select it, read its terms and **Accept** or **Decline** it. *Location* shows its town,
industry or substation. You have **60 days** to answer; an offer you do not answer lapses like
a declined one. **Declining never costs anything.** At most 4 offers and contracts are open at
a time.

**Contracts** (reward when met, penalty when missed; an accepted contract also appears in the
*Goals* list with its progress):

| Request | Requirement | Reward | Penalty |
|---|---|---|---|
| **Connect a town** | An unsupplied town near your grid: at least 90% of its demand served in a month, within 12-18 months. | 2 months of your sales (at least the price of a substation) plus half the price of a line to it | a quarter of the reward |
| **Power for an industry** | An industry near your grid: at least 90% of its power demand served in a month, within 12-18 months. | 3 months of sales plus half a line | a quarter of the reward |
| **Reliable supply** | One of your towns at 99% reliability or better in **every** month for 12 months; the first worse month fails it. | 3 months of sales | half a month of sales |
| **Renewables subsidy** (once wind or solar can be built) | Build new wind or solar capacity (10% of your thermal capacity, at least 10 MW) within 24 months. | 40% of the wind price of that capacity: **half paid when you accept**, half on completion | repay the advance plus 10% |
| **Interconnector deal** (from 1960, with a substation near the map edge) | Raise the sum of your interconnector levels by one within 12 months. | 60% of a first interconnector level plus a month of sales | a quarter of the reward |

**Events with a choice** (the price is paid when you accept; declining is free, but the event
happens anyway):

| Event | When | Choice |
|---|---|---|
| **Cold snap** / **heat wave** | Winter (1 in 4 each month) / summer from 1960 (1 in 5); forecast 5-9 days ahead; demand is 5-12% (heat: 3-6%, from 1980 5-10%) higher for 5-9 days, for every grid. | **Standby repair crews** for a sixth of a month's sales: during the spike your planned maintenance is deferred (units in maintenance come back at once) and failed units are repaired within 12 hours. Answer before the spike starts. |
| **Fuel price shock** | Historic: oil from October 1973 (+100%, 6 months) and June 1979 (+60%, 8 months), coal from March 1984 (+40%, 12 months, the miners' strike), gas from February 2022 (+150%, 9 months). Announced a month ahead. A company whose grid is less than 3 years old still buys on its long-term fuel contracts: the shock does not reach it. | A **fixed-price hedge** (a third of the extra cost at your last month's fuel bill): your plants burning that fuel pay the normal price. Worth it if you will keep burning it. |
| **Storm season** | Offered in September and October to grids with at least 8 spans. | **Tree cutting and line patrols** (a fifth of a month's sales, more for long grids): storm faults on your lines are halved for 5 months. |
| **Emission standard** | Announced in 1970, 1988 and 2001 (deadlines 1976, 1994 and 2008) to companies with coal plants (map power stations count as coal). | **Retrofit now** for 10% of the price of new coal plants of that capacity, or decline: at the deadline you are **fined twice the retrofit price** for the coal capacity you still run (nothing if you closed or replaced it). You have 90 days to decide. |

World events (weather, fuel shocks, emission standards) only come once a grid is a year old.
Rewards, penalties and prices are booked as **Contracts** (finances window, *Contracts* under
revenue; overview ledger, *Contracts and events*). There are no requests or events in the
tutorials and scenarios. The setting *Environment > Authorities > Requests and events* turns
new ones off (running contracts still finish).

## 13. Society: growth, ratings and opposition

**Growth.** Towns grow on their own. Reliable, affordable power counts like good transport
service in OpenTTD: a town with 98% reliability or more grows fastest; 90% to 98% still
helps; below 70% (or not supplied at all) the town grows slowly. A tariff above 130% costs
one level of service, above 200% two. On top of that, the supply speeds up or slows down
the growth interval: at the standard tariff 98% reliability keeps it as it is (the full
service level is already the fastest growth), 90% to 98% makes it about 17% slower and below
90% about 29% slower; the tariff scales this (cheap power down to 70% speeds growth up, up to
300% slows it down), and once more by the demand lost to the price (at 200% the interval is
about 2.9 times as long, at 300% 6 times). The tariff here is last month's average. The town
window shows the net effect.

**Decline.** A town you supply that gets less than 50% of its demand for more than 6 months
in a row loses houses: every month one house per 50 (at least one), the farthest from the
centre first, until the supply recovers.

**Ratings.** A month with 98% reliability and no blackout hour improves the town's rating
of your company; below 90% it drops, more with every blackout hour.

**Public opposition** (shown in the town window, updated at the start of every month) is
the sum of four causes, less goodwill and a community fund, between 0% and 100%:

| Cause | Level | Limit |
|---|---|---|
| Structures nearby | within the town's area plus 4 tiles, any company's: each pylon 4% times its line type (light 2%, heavy 7.2%, cable only 0%), substation 2%, wind turbine 6%, coal or oil plant 4%, gas plant 3%, hydro or pumped hydro 2%, battery 1% | 45% |
| Pollution | fuel burning power stations producing within 20 tiles, more when closer and bigger, and in proportion to their CO2 per MWh (a gas turbine counts about 40% of a coal plant) | 50% |
| Blackouts | 0.5% per blackout hour last month | 40% |
| High price | 4% for every 10% of last month's average tariff above 100% | 80% |

The town **remembers**: each cause moves a third of the way up to its level every month and
fades an eighth of the way down when the reason goes away (the price a quarter of the way
both ways). One month with 80 blackout hours adds about 13%, not 40%, and it fades over
about two years.

Structures alone (45% at most) never make a town refuse: it takes pollution, blackouts or a
high price on top.

**Goodwill.** Every month of reliable supply (99.5% or more, no blackout hour) at a fair
price (average tariff up to 120%) earns 1% goodwill, up to 20%; a month below 95% loses 4%.
Goodwill is subtracted from the opposition.

**Community fund.** The town window's *Community fund* button pays into a local fund (parks,
a community hall, local energy schemes): £100 per inhabitant in 2020s pounds (at least as for
500 inhabitants), with inflation; the town window shows the price. The opposition falls by
30% at once; the relief fades by 2.5% a month (a year in all), and the town accepts the next
fund 18 months after the last.

Opposition makes grid construction near the town more expensive (by the opposition
percentage; for lines scaled by the visibility of the line type) and from **60%** the town
**refuses** new grid structures and overhead lines near it. The error message names the
main cause and the ways out: underground cable is always accepted, the route planner's
*accepted* profile keeps lines away from the houses, and a community fund wins the town back.

## 14. Weather, renewables and storage

- **Wind** changes every hour (overview: wind %). Turbines produce nothing below 12%,
  their full 6 MW from 70%, and stop in storms (95% and more).
- **Solar** follows the time of day (peak at noon), the season (winter about half of the
  summer output) and the clouds (full cloud cover removes 70%).
- **Batteries** (20 MW, 80 MWh, built half charged) and **pumped hydro** (40 MW, 320 MWh,
  built half full) charge from surplus and at night from spare capacity of the cheapest
  plants; batteries keep 90%, pumped hydro 75% of the charged energy. They discharge in the
  evening peak (17:00-21:00) and whenever the island is short of power.
- **Storms** arrive on average every two months, last 6-15 hours and cover a radius of
  12-31 tiles. Every hour each line in the storm may fault: a standard line with a chance of
  1 in 40, a light line about 1 in 29, a heavy line about 1 in 67, a cable never. Faulted
  lines reclose after 8 hours. The news warns you when a storm covers one of your lines;
  storms elsewhere on the map are not reported.

## 15. Frequency and governors

After a disturbance (a line trip or a storm fault in an island, a generating unit failure,
or a demand change of more than 8% from one hour to the next, e.g. the morning ramp) the
game simulates 15 seconds of
the swing dynamics of the island: every fuel burning, hydro and nuclear plant is a rotating
machine; when load and generation no longer match, the frequency moves and the machines
swing against each other. Wind, solar, batteries and pumped hydro do not contribute. An interconnector
adds the neighbouring grid as a very large, stiff machine (section 8).

- A **unit failure** removes its output at once: the other machines' governors must make it
  up. Without enough running machines with spare capacity the frequency falls and load is shed.
- The **morning ramp** is mostly scheduled in advance and followed by secondary control;
  only a quarter of the hourly change hits the governors as a sudden step. A healthy grid
  barely notices it, but badly tuned governors (an oscillation that grows) still collapse
  from it.

- The **governor** of a power station changes its output in proportion to the frequency
  deviation. **Gain** (MW/Hz) is how strongly it reacts; **delay** (seconds) how late.
  Map power stations start at 30 MW/Hz and 0.2 s; your own plants at 30 MW/Hz per 80 MW of
  capacity and 0.2 s.
- **Good tuning**: a moderate gain with a short delay brings the frequency back quickly and
  the swing dies out.
- **Too little gain** (or none): the frequency sags further after a disturbance. If it
  falls more than **0.8 Hz**, automatic **under-frequency load shedding** cuts 20% of the
  island's customers for that hour (news: "Frequency dip").
- **Too much gain with too much delay**: the correction arrives when the frequency is
  already swinging back and pushes it further. The oscillation grows until the island loses
  synchronism: a **collapse** (news: "Grid collapse"), a blackout of the whole island for
  that hour.
- Load shedding events and collapses count for the regulator (section 12).
- **Rule of thumb**: keep *gain x delay* below about 6 (MW/Hz x s) per 80 MW of plant
  capacity, for example 30 MW/Hz with 0.2 s, or 60 MW/Hz with 0.1 s. A larger plant has a
  heavier rotor and tolerates a gain larger in proportion: the default 56 MW/Hz with 0.2 s of
  a 150 MW nuclear plant is as safe as 30 MW/Hz on an 80 MW plant. Measured in the two
  shipped regions (map power stations of about 80 MW):

  | gain (MW/Hz) | delay 0 s | 0.1 s | 0.2 s | 0.3 s |
  |---|---|---|---|---|
  | 20-30 | stable | stable | stable | collapses |
  | 40 | stable | stable | marginal | collapses |
  | 50-60 | stable | stable | collapses | collapses |
  | 100 | stable | collapses | collapses | collapses |

- Tune with the structure window of the substation at the power station (Gain -/+,
  Delay -/+). The buttons set every plant of yours on that substation to the same values.
  Check the result in the stability overlay and the "last event" line.

## 16. Phase-shifting transformers

In a **meshed** grid (more than one path between two points) power splits over the paths by
their reactance, and a short path can be overloaded while a long one idles. A phase-shifting
transformer (PST) on a line adds an angle shift that pushes power away from that line (or
towards it). Open the structure window at one end of the line, select it with *PST line*,
and use *Shift -/+* (20 mrad per click, up to +-300 mrad). The first change installs the
transformer (a one-time cost). A PST has **no effect on a radial line**: if a line is the
only path, its flow is fixed by the demand behind it. Rebuilding one path as a heavy line or
cable (lower reactance) also moves flow onto it.

## 17. Route planner profiles

The planner searches a route between two of your substations (at most 200 tiles apart),
places pylons and spans (at most the longest span of the selected line type) and shows
three options:

- **Cheap** (red): shortest and cheapest; ignores where people live. Crosses towns, which
  raises opposition.
- **Balanced** (yellow): avoids the worst places at a small extra cost.
- **Accepted** (green): keeps out of sight of towns (up to twice the town radius), longer and
  more expensive, but with the least opposition.

Water, slopes and obstacles (houses, roads, rails) make a route more expensive. Tip: build
lines near towns with the accepted profile; the town keeps letting you build.

## 18. Scenarios and tutorials

Start them with **Tutorials** on the main menu (they are savegames with your company already
in place; the same files are listed under *Play Scenario* and *Load Game*):

| File | What you learn |
|---|---|
| `opengtd_tutorial.sav` | First grid: substations, line, tariff, reliable month, wind, reserve (7 steps). |
| `opengtd_tutorial_stability.sav` | Stability and governors (3 steps). |
| `opengtd_tutorial_economy.sav` | Economy and public opinion (4 steps). |
| `opengtd_weak_region.sav` | Challenge: a weak, unstable region. |

The tutorials and the weak region are set in 1950 but have every technology available.
**While a tutorial runs**, nothing random spoils it: generating units fail only when a step
says so, there are no storms, and the regulator does not assess your company (no fines,
bonuses, price cap or licence strikes; the overview says "not assessed (tutorial)"). Once its
last step is done, the game continues with all its risks. The weak region is a challenge, not
a tutorial: it has outages, storms and the regulator.
When a tutorial starts the map scrolls to its town and the Story Book opens with an
introduction. Each step has a Story Book page and a goal; completed goals are ticked.
Free play (*New Game*) starts in 1950 by default with the unlock years of section 7.

![Story Book page of the first tutorial](img/story.png)

### First grid (`opengtd_tutorial.sav`)
1. Build a substation near the centre of the town (within 12 tiles).
2. Build a substation within 6 tiles of the named power station.
3. Connect them with the Line tool (or the planner) until the town receives power.
4. Open the overview and change the tariff (any value other than 100%).
5. Keep the town supplied for a whole month with at least 98% reliability.
6. Build a wind turbine within 6 tiles of your substation and wait for wind.
7. **Your power station failed: add reserve.** The station's only unit fails on purpose and
   stays out until you act. Build a gas turbine (or a battery, for a short outage) within 6
   tiles of your town substation with *Plant*. The step is done when the town has been fully
   supplied for 2 days in a row while the station is still out; then the station is repaired.
   The first grid (station takeover, two substations, the line and the wind turbine) costs
   about £1.04M of your £2M, so a gas turbine (£375,000 at the tutorial's *Low* cost setting)
   or a battery (£450,000) fits.

### Stability and governors (`opengtd_tutorial_stability.sav`)
A town hangs on a line of about 45 tiles from a power station whose governors are set to
100 MW/Hz and 0.8 s. Every morning ramp collapses the region.
1. **See the problem.** Switch the overlay to *Stability* and wait: within the first day
   the news reports a collapse, and the squares turn red.
2. **Retune.** Click your substation at the power station. Press *Gain -* until the gain
   is at most 30 MW/Hz (7 clicks) and *Delay -* until the delay is at most 0.2 s (6 clicks).
3. **Prove it.** 30 days without a collapse or load shedding (each event restarts the
   count). After the next morning ramp the squares are green or yellow.

### Economy and public opinion (`opengtd_tutorial_economy.sav`)
Your company already supplies a town from a nearby power station.
1. Raise the tariff to 150% or more (*Overview*, *Tariff +10%* five times).
2. Open the town window and wait for the monthly update: the price raises opposition
   (10% at 150%).
3. Lower the tariff to 100% or less.
4. Build a substation within 12 tiles of the second town, open the planner between the
   substation at the power station and the new one, and click *Build accepted*. The step
   is done when the second town is supplied and at most 2 pylons stand near it.

### The weak region (`opengtd_weak_region.sav`)

![The weak region: one long line, wind turbines and a battery](weak_region_headless.png)

A town at the end of one long line (up to 70 tiles) with 4 wind turbines and a battery; the
power station's governors are set to 300 MW/Hz and 1.2 s, so the region collapses several
times a day and the town's reliability, rating and opinion of you sink.

How to tune the governors in the weak region:
1. Click your substation at the power station (the Story Book has a button that scrolls
   there). The power station line shows "governor gain 300 MW/Hz, delay 1.2 s".
2. Press *Delay -* 10 times (to 0.2 s) and *Gain -* 27 times (to 30 MW/Hz). Any combination
   from the table in section 15 marked stable works, for example 60 MW/Hz with 0.1 s.
3. Switch the overlay to *Stability* and wait for the next morning (demand rises at 06:00
   and 07:00): the squares should be green or yellow and the overview's collapse counter
   should stop increasing. In our tests the region then served 100% of its demand, except
   in a month when the power station's single unit fails (section 7): a few days of blackout
   that no governor tuning can prevent, only a second unit or a line to another plant.
4. Then rebuild the town's trust: keep the price moderate; blackouts from the collapses
   raised its opposition, which the town remembers: it fades slowly over the following months without blackouts.

## 19. Strategy tips by era

These follow from the rules above; the years are those of free play.

**1950s start.**
- Take over a map power station first: it costs only a substation and a line, while a new
  30 MW coal plant costs £1.5M of your £2M loan. Prefer one with a coal mine within 24
  tiles (fuel 40% cheaper).
- Without a map power station: coal (cooling water within 4 tiles) is the cheap fuel;
  hydro (river and hills) burns nothing; pumped hydro (from 1930) covers the evening peak;
  gas turbines arrive in 1955 and are cheap to build but dear to run, good for peaks only.
- Demand is small (10 kW per inhabitant at the 18:00 peak): light lines (33 kV, 50 MW, 0.4
  times the price and half the opposition) are enough for short feeders to small towns,
  but lose a lot over long distances; use standard lines for trunks.
- The regulator is lenient (240 blackout minutes, 3 frequency events a month), but keep
  *gain x delay* below 6 anyway: collapses cost sales, penalties and town growth.
- A cold coal plant ramps 50% per hour: keep it running into the evening peak.

**1970s.**
- Nuclear (from 1960) has by far the cheapest fuel and no CO2, but costs £22.5M for 150 MW,
  runs at 70% or more (105 MW) before any wind or solar and ramps only 10% per hour: build it when your island
  takes that much power day and night, or with pumped storage or an interconnector to
  absorb the surplus. Keep it well away from towns.
- Demand grows with appliances and electric heating (winter peaks, higher night load):
  heavy double circuits (400 kV, 1,500 MW, four times the price of a standard line per tile)
  once a trunk carries more than two standard lines, and keep an eye on the loading overlay.
- The 1974 and 1979 oil shocks make oil the dearest fuel for the rest of the century: do
  not rely on oil plants; gas turbines are the peakers.
- From 1970 the regulator allows 120 minutes and 2 events a month.
- An interconnector (any year) imports cheaply at night and stabilises the frequency.

**1990s.**
- Combined cycle gas (from 1990: 40 MW, 52%, 380 kg CO2) is usually cheaper to run than
  coal until about 2010 and emits far less.
- The first CO2 target, announced in 1990, asks for less than 800 kg/MWh by 2005: a fleet of
  only coal (950 kg) misses it; mix in gas, nuclear, hydro or wind (from 1980).
- Air conditioning adds summer afternoon peaks.
- The regulator allows 60 minutes and only 1 frequency event a month: retune governors,
  avoid long single lines to big towns, add parallel paths.

**2010s and later.**
- The carbon price (from 2005) rises steeply from 2018: 56% of the standard MWh price per
  tonne in 2022, 80% in 2030. Coal pays most of a second price for every MWh it sells; the
  merit order runs it after gas, so an old coal plant earns little: replace it.
- Targets: below 550 kg/MWh by 2020, 250 by 2035, 50 by 2050. Only nuclear, hydro,
  renewables and storage emit nothing.
- Gas is very dear from 2022 (the price spike): coal and gas swap places in the merit
  order, but the carbon price still counts against coal.
- Batteries (2010, 90% efficient) and solar (2000) arrive; vehicles and heat pumps move
  the peak later and fill the night.
- From 2010 the regulator allows **no** frequency events and 20 blackout minutes (10 from
  2030): every load shedding or collapse is fined. Interconnectors and well-tuned governors
  are your protection; cables keep storms off critical lines.

## 20. Console commands useful to players

Open the console with the key below Esc (`~`/`^`).

| Command | What it does |
|---|---|
| `gtd_report` | Prints the grid state: trips, cascades, storms, frequency events, towns (supply, reliability, opposition), your ledger and plants. |
| `gtd_prices` | Prints the current construction prices of grid structures (including a gas turbine), line per tile, phase shifter, and your price per MWh. |
| `gtd_tileinfo <tile>` | Describes the grid structure on a tile (same text as the structure window). |
| `gtd_probe <tile>` / `gtd_probe all` | Phase angles and flows at a bus or line, or of the whole grid (section 4). |
| `gtd_overlay off\|wires\|loading\|stability\|phase` | Sets the map overlay. |
| `gtd_show toolbar\|overview\|story\|goals\|help\|manual\|town\|scenario` | Opens a window (`scenario` scrolls to the scenario town). |
| `gtd_stats` / `gtd_stats_window [<page 0-6> [<company> \| all]]` | Prints the monthly statistics, or opens the statistics window on a page. |
| `gtd_demand <year> <month> [<climate>]` | Prints the demand curve of any month (section 9). |
| `gtd_plants` | Lists all power plants with type, owner, output and stored energy. |
| `gtd_linetypes` | Counts the spans of every line type and lists the interconnectors. |
| `gtd_hash` | Prints a hash of the grid state (to compare games). |
| `gtd_events` | Lists your requests and events with their state, terms and the *Contracts* ledger line. |
| `gtd_event_respond <id>\|last accept\|decline` | Answers an offer (as the window's buttons do). |

The other `gtd_*` commands are test tools (creating scenarios, auto-playing tutorials,
stress tests) and are refused in multiplayer games.

## 21. FAQ and troubleshooting

**My town is not supplied.** Its centre must be within 12 tiles of a substation, and that
substation must be connected by lines to a generator. If another company's substation is
closer, that company supplies the town.

**I pay blackout penalties although I built nothing there.** A substation of yours within
12 tiles of a town makes you its supplier, connected or not. Connect it or demolish it.

**The power station does not run for me.** You need a substation within 6 tiles of the
power station; another company's substation that is closer wins it while they keep it.

**"... is not available before ...".** The technology is not invented yet in free play
(section 7); the Plant list shows the year.

**"... needs cooling water / a river / a height difference ...".** Coal, oil, combined
cycle and nuclear plants need water nearby; hydro a river and hills; pumped hydro water and
a steep slope (section 7).

**"Can't build: public opposition in ... is too high".** The town's opposition is 60% or
more. Lower your tariff, avoid blackouts, remove pylons near the town, build farther away
(the accepted route), or use an underground cable from substations or pylons outside the
town's area. Opposition is recalculated at the start
of each month.

**Lines keep tripping.** Check the loading overlay. Rebuild the line as a heavy double
circuit, add a parallel line, use a phase shifter in a meshed grid to move power off the
overloaded line, or add generation closer to the load. Tripped lines come back after 6
hours.

**"... underground cable too long".** A cable run between two substations or junctions may
be at most 40 tiles; put a substation or a junction in between, or use overhead lines.

**"Grid collapse" news, or a monthly fault report full of collapses.** Your governors are tuned too aggressively (section
15). Lower delay first, then gain.

**"Frequency dip... load shedding".** The frequency fell more than 0.8 Hz: raise the
governor gain a little (keeping the delay short), add generation to the island, or add an
interconnector.

**My wind turbine produces nothing.** It needs a substation of yours within 6 tiles and at
least 12% wind; in storms turbines stop.

**My wind turbines produce less when my nuclear plant runs.** Nuclear plants run at 70% or
more and come before wind and solar in the dispatch, so renewables are curtailed first. The
surplus also charges storage or is exported through an interconnector; only when nothing can
take it is the nuclear output reduced below 70%.

**Where are roads, trains and stations?** OpenGTD is grid-only: towns and industries grow
on their own, and fuel is bought on the market.

**Where do I find the manual?** Main toolbar help menu > *Help & manuals* > *OpenGTD manual*, or the *?* button on
the Power Grid toolbar. The file is `docs/opengtd/MANUAL.md`.
