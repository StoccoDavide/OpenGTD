# OpenGTD player manual

OpenGTD is a power grid tycoon built on OpenTTD 16.0. You run a power company: you take
over power stations, build substations, pylons and overhead lines, add wind, solar and
batteries, set your electricity price and keep the frequency stable. You build **only the
grid**: there are no roads, railways, vehicles or stations to build. Towns and industries
develop on their own, and towns grow faster when they receive reliable, affordable power.

This manual is also available in the game: main toolbar help menu > *Help & manuals* >
**OpenGTD manual**, and the **?** button on the Power Grid toolbar.

Contents

1. Quick start: the first 10 minutes
2. The Power Grid toolbar
3. Windows: structure, overview, route planner, town
4. Overlays: wires, loading, stability, phase angle
5. How the grid works: substations, lines, flows and protection
6. Economy: tariff, fuel, maintenance, penalties
7. Society: growth, ratings and public opposition
8. Weather, renewables and batteries
9. Frequency and governors
10. Phase-shifting transformers
11. The route planner profiles
12. Scenarios and tutorials (with walkthroughs)
13. Console commands useful to players
14. FAQ and troubleshooting

Prices of construction, maintenance and fuel are documented in
[ECONOMICS.md](ECONOMICS.md); this manual does not repeat exact amounts. In the game,
holding Shift while you use a tool shows its cost estimate instead of building,
and the grid overview shows your current price per 100 MWh.

---

## 1. Quick start: the first 10 minutes

The fastest way to learn is the tutorial: *Load Game* > `opengtd_tutorial.sav`. It walks
you through the same steps as below with goals and Story Book pages.

![The Power Grid toolbar, a substation window and the overview](img/toolbar.png)

1. **Find a town and a power station.** The Power Grid toolbar opens at game start. If
   you closed it, click the **Power grid** button (pylon icon) on the main toolbar.
   Power stations are the industries with the tall chimneys; they have no owner yet.
2. **Build a substation near the town centre** (toolbar: *Substation*). A substation
   supplies every town whose centre is at most **12 tiles** away.
3. **Build a substation next to the power station.** The power station belongs to the
   company whose substation is closest to it within **6 tiles**.
4. **Connect the two substations.** Click *Line*, click the first substation, then click
   the land every few tiles: each click on empty land builds a pylon and strings a wire to
   it. A span is at most **10 tiles** long. End with a click on the other substation.
   Or use *Planner* and let the route planner place all pylons for you (section 11).
5. **Check the result.** Click a substation: it shows demand, served power, generation and
   the flow on each line. Open the town window: it now says who supplies the town.
6. **Set your price.** *Overview* > *Tariff +10%* / *Tariff -10%*.
7. **Watch your money.** Sales are booked every day; maintenance every month. If the
   balance shrinks, see section 6.

What to do next: connect more towns, take over more power stations, add renewables and
batteries, and keep the reliability at 98% or more.

## 2. The Power Grid toolbar

| Button | What it does |
|---|---|
| **Pylon** (hotkey 1) | Builds a high voltage pylon. A pylon carries at most 4 line spans. |
| **Substation** (2) | Builds a substation: the node where towns, industries, power stations and plants connect. At most 8 spans. |
| **Line** (3) | Click a pylon or substation, then further pylons/substations. A click on empty land builds a pylon and connects it. A white rubber band shows the next span; red means it is longer than 10 tiles. |
| **Cut** (4) | Removes one span: click both ends. |
| **Line type** (dropdown) | Selects the line type built by the line tool, the planner and *Rebuild*: light (wooden poles, cheap, low capacity), standard, heavy double circuit (tall pylons, high capacity, more opposition) or underground cable (expensive, invisible, immune to storms, short runs only). |
| **Rebuild** (9) | Rebuilds a span as the selected line type: click both ends. You pay the difference of the build costs. |
| **Wind** (5), **Solar** (6), **Battery** (7) | Build a wind turbine (6 MW), a solar farm (5 MW) or a battery (20 MW, 80 MWh). They connect to your closest substation within 6 tiles. |
| **Plant** (P) | Opens the list of power station technologies (section 8a): capacity, build cost, fuel and CO2 of those available this year; the others are greyed with their unlock year. Pick one, then click the site. |
| **Planner** (8) | Click two of your substations: the planner proposes three routes (section 11). |
| **Interconnector** (0) | Click one of your substations near the map edge to build an interconnector to the neighbouring grid or raise its capacity (100, 250, 500 MW); Ctrl+click lowers it. It imports when the market price is below the cost of your most expensive running plant or when you are short of power, and exports surplus when the market pays more than your fuel. Imports are booked as fuel, exports as sales. |
| **Dynamite** (D) | Demolishes structures (their spans are removed with them). |
| **Overlay** (O) | Cycles what the map overlay shows: *Hidden*, *Wires*, *Loading*, *Stability*, *Phase angle* (section 4). |
| **Overview** (Shift+G, also a global hotkey) | Opens the grid overview window. |
| **?** | Opens this manual. |
| **Probe** (I) | Click a substation, pylon, power plant or line to open a live window with phase angles, line flows, heating and frequency there (section 4). While the probe is active, hovering a line shows its flow and angle difference. |

Clicking any of your grid structures on the map opens its **structure window**.

Construction near a town costs more when the town opposes you, and is refused when the
opposition is 60% or more (section 7).

## 3. Windows

### Structure window (click a substation, pylon or plant)

![Structure window of a substation](img/structure.png)

- *Demand / Served / Generation* of the substation in the last game hour.
- Towns it supplies with served and demanded MW and last month's reliability;
  industrial customers.
- Plants connected to it: power station output / capacity, fuel stock, **governor gain and
  delay**; wind, solar and battery output (battery: state of charge).
- Each line: the other end, flow in MW, loading in percent, *TRIPPED* when open, the phase
  shift when a phase-shifting transformer is installed.
- After a frequency event: the lowest frequency deviation and the damping, *UNSTABLE* if the
  area lost synchronism.
- Buttons: **Gain - / Gain +** (10 MW/Hz per click, 0-400), **Delay - / Delay +**
  (0.1 s per click, 0-3.0 s) tune the governors of every power station of yours on this
  substation (section 9). **PST line** selects a line of this structure, **Shift - /
  Shift +** change its phase shift by 20 mrad (section 10). The location button scrolls
  the map to the structure.

### Grid overview (toolbar *Overview*)

![The grid overview](img/overview.png)

Substations, pylons, spans (total length, tripped), wind/solar/battery counts, weather
(wind and cloud percentage, storm hours left), the count of line trips, load shedding events
and collapses, the last frequency event (lowest/highest deviation in mHz, damping), the
tariff and the price of 100 MWh, energy sold this month and last month, and the ledger:
sales, fuel purchases, maintenance and blackout penalties for this and last month.
*Tariff -10% / +10%* change your tariff (50% to 300%).

### Route planner (toolbar *Planner*, then two substations)

![Route planner: three options drawn on the map](img/planner.png)

Lists three options with cost, length, pylons, opposition and houses nearby, and draws them
on the map: **cheap** (red), **balanced** (yellow), **accepted** (green). *Build ...* builds
the chosen route. See section 11.

### Town window

![Town window with the electricity section](img/town.png)

OpenGTD adds an *Electricity* section:
- who supplies the town, served and demanded MW (or "not supplied" and the peak demand);
- last month's reliability and blackout hours;
- whether the power supply makes the town grow faster or slower, and by how much;
- the **public opposition** to power infrastructure, "(refuses new construction)" from 60%,
  and its causes: pylons nearby, pollution, blackouts, high price.

### Story Book and Goals

Tutorials explain every step on a Story Book page (main toolbar: Story Book) with buttons
that scroll the map to the town or power station, and list the current step in the Goals
window.

## 4. Overlays

The *Overlay* button cycles through:

- **Hidden**: no wires (structures are still on the map).
- **Wires**: all lines in dark grey; tripped lines dashed red.
- **Loading**: each line coloured by its loading: green below 50%, yellow below 80%, orange
  below 100%, red at 100% or more. Tripped lines are dashed red.
- **Stability**: after a frequency event (section 9) every substation and junction of the
  affected island gets a square. Green: well damped. Yellow: damping below 15%. Orange:
  damping below 5% or a frequency dip of more than 0.5 Hz. Red: the island lost
  synchronism. The bigger the square, the bigger the angle swing at that node.

![Loading overlay](img/loading.png)

![Stability overlay in the stability tutorial after a collapse: the red square at the town substation](img/stability.png)

### Phase angle overlay and the Probe tool

Every node of an AC grid has a **voltage phase angle**. Power flows from nodes with a
higher angle to nodes with a lower angle. The flow on a line is its susceptance (which
falls with the length of the line) times the angle difference across it. A large angle
difference across a line or a region therefore means that the line is heavily stressed: it
is close to its rating and, after a disturbance, closer to losing synchronism. A long line
needs a larger angle difference than a short one to carry the same power.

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
- a power station or your wind, solar or battery: the bus it feeds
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
  minus angle there), the flow in MW (*out* or *in*), its share of the 200 MW limit, the
  conductor **heating** (100% is the steady heating at the limit; the line trips at 115%)
  and any phase shifter

For a line it shows both ends, the susceptance and the angles. A short explanation at the
bottom of the window says how to read it.

![Probe window at a town bus, with the phase angle overlay label next to the bus](img/probe.png)

![Phase angle overlay: arrows show the direction of flow on every line](img/phase_angle.png)

Console: `gtd_probe <tile>` prints the same data, and `gtd_probe all` prints every bus,
line and island.

## 5. How the grid works

- **Buses.** Substations, and pylons where more than two lines meet, are nodes. A chain of
  pylons with two spans each is one electrical branch whose reactance grows with its total
  length.
- **Connections.** A town is supplied by the closest substation (of *any* company) within 12
  tiles of its centre. Other industries within 6 tiles of a substation are customers too
  (4 MW each). Power stations connect to the closest substation within 6 tiles of the
  industry; your wind, solar and batteries to your closest substation within 6 tiles.
- **Demand** is 10 kW per inhabitant at the evening peak and follows a daily curve (lowest
  at night, about 53% of the peak; highest at 18:00).
- **Every game hour** (24 per day) the grid finds its islands (parts connected by lines in
  service), dispatches the plants of each island (renewables first, then power stations,
  batteries for the evening peak and for shortfalls), and computes the flow on every line
  (DC power flow). If generation is short, every customer in the island gets the same
  share; an hour in which a town gets less than 90% of its demand is a **blackout hour**.
- **Line rating** is 200 MW per branch.
  - Above **150%** a line trips at once. The flows are recomputed; other lines may now be
    overloaded and trip too (a **cascade**).
  - A sustained overload heats the conductor; it trips when the heating reaches its limit,
    which happens when the loading stays above about 107% for some hours.
  - Tripped lines **reclose automatically after 6 hours**. Lines faulted by a storm reclose
    after 8 hours.
  - Each trip of your lines is reported in the news.

## 6. Economy

Prices are **historic**: the game starts in 1950 and every price is a 2020s figure
scaled back to 1950 pounds. From then on, the game's inflation applies. Exact amounts are in
[ECONOMICS.md](ECONOMICS.md).

Grid money appears in the normal company finances:
- *Electricity Sales* (revenue)
- *Fuel*
- *Blackout Penalties*
- *Infrastructure* (maintenance)
- *Construction*

The grid overview ledger shows the same amounts in detail.

- **Sales**: every MWh served earns the standard price times your tariff. Booked daily.
- **Tariff**: 50% to 300% in steps of 10% (*Overview*). Higher tariffs earn more per MWh but
  slow town growth (section 7) and add price opposition; below 100% towns grow faster.
- **Fuel**: power stations burn coal or oil. Fuel already delivered to the power station is
  used first; the rest is bought on the market automatically. You never transport fuel
  yourself. Market prices follow history (for example the oil shocks of the 1970s), and
  power stations become more efficient over the years. A power station with a coal mine or
  oil well within 24 tiles pays only 60% of the market price for that fuel.
- **Maintenance**: every month, a yearly share of the build price for every pylon,
  substation, wind turbine, solar farm, battery, phase shifter and tile of line (1.5 to 3%
  a year). Power stations you run also cost a fixed amount per MW of capacity, plus a
  little per MWh generated.
- **Blackout penalties**: for every MWh a town you supply does not receive, you pay a
  compensation of about 3 times the standard price. Compensation is owed once the town's
  substation is connected to generation, or if the town already had power earlier in the
  month. A substation built before its line therefore costs nothing until it is connected.
- **Construction** costs more near towns with public opposition (section 7).
  Demolishing a structure or cutting a line costs a tenth of its construction price.

## 7. Society: growth, ratings and opposition

**Growth.** Towns grow on their own. Reliable, affordable power counts like good transport
service in OpenTTD: a town with 98% reliability or more grows fastest; 90% to 98% still
helps; below 70% (or not supplied at all) the town grows slowly. A tariff above 130% costs
one level of service, above 200% two. On top of that, the supply speeds up or slows down
the growth interval: 98% reliability makes it about 67% faster at the standard tariff, below
90% it is about 29% slower; the tariff scales this (cheap power down to 70% helps, up to
200% hurts). The town window shows the net effect.

**Ratings.** A month with 98% reliability and no blackout hour improves the town's rating
of your company; below 90% it drops, more with every blackout hour.

**Industries.** An industry within 6 tiles of a substation is a customer. Each month there
is a 1 in 6 chance that its production changes: with 98% or more power it grows by 10%,
below 80% it shrinks by 10%.

**Public opposition** (shown in the town window, updated at the start of every month) is
the sum of four causes, at most 100%:

| Cause | How it adds up | Limit |
|---|---|---|
| Pylons nearby | within the town's area plus 4 tiles: each pylon 4%, substation 2%, wind turbine 6%, battery 1% (any company's) | 60% |
| Pollution | power stations producing within 20 tiles, more when closer and bigger | 50% |
| Blackouts | 0.5% per blackout hour last month | 40% |
| High price | 2% for every 10% of tariff above 100% | 40% |

Opposition makes grid construction near the town more expensive (by the opposition
percentage) and from **60%** the town **refuses** new grid structures and lines near it.
Opposition falls again when its causes go away: fewer pylons in sight, a lower price, no
blackouts.

## 8. Weather, renewables and batteries

- **Wind** changes every hour (overview: wind %). Turbines produce nothing below 12%,
  their full 6 MW from 70%, and stop in storms (95% and more).
- **Solar** follows the time of day (peak at noon), the season (winter about half of the
  summer output) and the clouds (full cloud cover removes 70%).
- **Batteries** (20 MW, 80 MWh, built half charged) charge from surplus renewables and at
  night (00:00-06:00) from spare power station capacity, with 90% charging efficiency. They
  discharge in the evening peak (17:00-21:00) and whenever the island is short of power.
- **Storms** arrive on average every two months, last 6-15 hours and cover a radius of
  12-31 tiles. Every hour each line in the storm has a 1 in 40 chance of a fault; faulted
  lines reclose after 8 hours. The news warns you.

## 8a. Building power stations

You build and own your generation. The map's power station industries still work (a
substation within 6 tiles takes one over), but a game needs none of them.

| Technology | MW | From | Fuel, efficiency | CO2 kg/MWh | Site |
|---|---|---|---|---|---|
| Coal | 30 | always | coal, 36% | 950 | water within 4 tiles (cooling) |
| Oil | 20 | always | oil, 33% | 800 | water within 4 tiles |
| Gas turbine (open cycle) | 25 | 1955 | gas, 30% | 650 | anywhere (air cooled) |
| Combined cycle gas | 80 | 1990 | gas, 52% | 380 | water within 4 tiles |
| Hydro (reservoir) | 20 | always | none | 0 | river within 2 tiles and 2 height levels within 3 tiles |
| Nuclear | 150 | 1960 | uranium, 33% | 0 | water within 3 tiles; never near a town (see below) |
| Pumped hydro storage | 40 (320 MWh) | 1930 | stores energy, 75% round trip | 0 | water within 3 tiles and 3 height levels within 4 tiles |
| Wind, solar, battery | 6, 5, 20 | 1980, 2000, 2010 | none | 0 | anywhere |

The unlock years apply in free play; the tutorials and the weak region have everything.
Nuclear plants face strong opposition: inside a town's concern radius they are always refused,
up to twice that distance they are refused when the town already opposes you by 25% or more.
Fuel burning plants pollute nearby towns like the map's power stations.

**Dispatch.** Every hour each island runs: the must-run part first (nuclear never below 70%,
hydro minimum flow 20%), then wind and solar, then the plants with the cheapest fuel per MWh
(nuclear, coal, combined cycle, gas turbine, oil); in the evening peak (17:00-21:00) hydro and
storage come before fuel. Plants ramp up at a limited rate per hour (nuclear 10%, coal 50%, gas
turbine 100%), so start them before the peak. Hydro has water for 12 full-power hours per day.
Pumped hydro and batteries charge from surplus and at night from spare capacity.

## 9. Frequency and governors

After a disturbance (a line trip or a storm fault in an island, or a demand change of more
than 8% from one hour to the next, e.g. the morning ramp) the game simulates 15 seconds of
the swing dynamics of the island: every power station is a rotating machine; when load and
generation no longer match, the frequency moves and the machines swing against each other.

- The **governor** of a power station changes its output in proportion to the frequency
  deviation. **Gain** (MW/Hz) is how strongly it reacts; **delay** (seconds) how late.
  The default is 30 MW/Hz and 0.2 s.
- **Good tuning**: a moderate gain with a short delay brings the frequency back quickly and
  the swing dies out.
- **Too little gain** (or none): the frequency sags further after a disturbance. If it
  falls more than **0.8 Hz**, automatic **under-frequency load shedding** cuts 20% of the
  island's customers for that hour (news: "Frequency dip").
- **Too much gain with too much delay**: the correction arrives when the frequency is
  already swinging back and pushes it further. The oscillation grows until the island loses
  synchronism: a **collapse** (news: "Grid collapse"), a blackout of the whole island for
  that hour.
- **Rule of thumb**: keep *gain x delay* below about 6 (MW/Hz x s), for example 30 MW/Hz
  with 0.2 s, or 60 MW/Hz with 0.1 s. Measured in the two shipped regions:

  | gain (MW/Hz) | delay 0 s | 0.1 s | 0.2 s | 0.3 s |
  |---|---|---|---|---|
  | 20-30 | stable | stable | stable | collapses |
  | 40 | stable | stable | marginal | collapses |
  | 50-60 | stable | stable | collapses | collapses |
  | 100 | stable | collapses | collapses | collapses |

- Tune with the structure window of the substation at the power station (Gain -/+,
  Delay -/+). Check the result in the stability overlay and the "last event" line.

## 10. Phase-shifting transformers

In a **meshed** grid (more than one path between two points) power splits over the paths by
their reactance, and a short path can be overloaded while a long one idles. A phase-shifting
transformer (PST) on a line adds an angle shift that pushes power away from that line (or
towards it). Open the structure window at one end of the line, select it with *PST line*,
and use *Shift -/+* (20 mrad per click, up to +-300 mrad). The first change installs the
transformer (a one-time cost). A PST has **no effect on a radial line**: if a line is the
only path, its flow is fixed by the demand behind it.

## 11. Route planner profiles

The planner searches a route between two of your substations (at most 200 tiles apart),
places pylons and spans (at most 10 tiles) and shows three options:

- **Cheap** (red): shortest and cheapest; ignores where people live. Crosses towns, which
  raises opposition.
- **Balanced** (yellow): avoids the worst places at a small extra cost.
- **Accepted** (green): keeps out of sight of towns (up to twice the town radius), longer and
  more expensive, but with the least opposition.

Water, slopes and obstacles (houses, roads, rails) make a route more expensive. Tip: build
lines near towns with the accepted profile; the town keeps letting you build.

## 12. Scenarios and tutorials

Load them with *Load Game* (they are savegames with your company already in place):

| File | What you learn |
|---|---|
| `opengtd_tutorial.sav` | First grid: substations, line, tariff, reliable month, wind (6 steps). |
| `opengtd_tutorial_stability.sav` | Stability and governors (3 steps). |
| `opengtd_tutorial_economy.sav` | Economy and public opinion (4 steps). |
| `opengtd_weak_region.sav` | Challenge: a weak, unstable region. |

When a tutorial starts the map scrolls to its town and the Story Book opens with an
introduction. Each step has a Story Book page and a goal; completed goals are ticked.

![Story Book page of the first tutorial](img/story.png)

### First grid (`opengtd_tutorial.sav`)
1. Build a substation near the centre of the town (within 12 tiles).
2. Build a substation within 6 tiles of the named power station.
3. Connect them with the Line tool (or the planner) until the town receives power.
4. Open the overview and change the tariff (any value other than 100%).
5. Keep the town supplied for a whole month with at least 98% reliability.
6. Build a wind turbine within 6 tiles of your substation and wait for wind.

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
   from the table in section 9 marked stable works, for example 60 MW/Hz with 0.1 s.
3. Switch the overlay to *Stability* and wait for the next morning (demand rises at 06:00
   and 07:00): the squares should be green or yellow and the overview's collapse counter
   should stop increasing. In our tests the region then served 100% of its demand every
   month.
4. Then rebuild the town's trust: keep the price moderate; blackouts from the collapses
   raised its opposition, which falls again after a month without blackouts.

## 13. Console commands useful to players

Open the console with the key below Esc (`~`/`^`).

| Command | What it does |
|---|---|
| `gtd_report` | Prints the grid state: trips, cascades, storms, frequency events, towns (supply, reliability, opposition), your ledger and plants. |
| `gtd_prices` | Prints the current construction prices of grid structures, line per tile, phase shifter, and your price per 100 MWh. |
| `gtd_tileinfo <tile>` | Describes the grid structure on a tile (same text as the structure window). |
| `gtd_overlay off\|wires\|loading\|stability` | Sets the map overlay. |
| `gtd_show toolbar\|overview\|story\|goals\|help\|manual\|town\|scenario` | Opens a window (`scenario` scrolls to the scenario town). |
| `gtd_hash` | Prints a hash of the grid state (to compare games). |

The other `gtd_*` commands are test tools (creating scenarios, auto-playing tutorials,
stress tests) and are refused in multiplayer games.

## 14. FAQ and troubleshooting

**My town is not supplied.** Its centre must be within 12 tiles of a substation, and that
substation must be connected by lines to a generator. If another company's substation is
closer, that company supplies the town.

**I pay blackout penalties although I built nothing there.** A substation of yours within
12 tiles of a town makes you its supplier, connected or not. Connect it or demolish it.

**The power station does not run for me.** You need a substation within 6 tiles of the
power station; another company's substation that is closer wins it while they keep it.

**"Can't build: public opposition in ... is too high".** The town's opposition is 60% or
more. Lower your tariff, avoid blackouts, remove pylons near the town, or build farther
away (the accepted route). Opposition is recalculated at the start of each month.

**Lines keep tripping.** Check the loading overlay. Add a parallel line, use a phase shifter
in a meshed grid to move power off the overloaded line, or add generation closer to the
load. Tripped lines come back after 6 hours.

**"Grid collapse" news every morning.** Your governors are tuned too aggressively (section
9). Lower delay first, then gain.

**"Frequency dip... load shedding".** The frequency fell more than 0.8 Hz: raise the
governor gain a little (keeping the delay short) or add generation to the island.

**My wind turbine produces nothing.** It needs a substation of yours within 6 tiles and at
least 12% wind; in storms turbines stop.

**Where are roads, trains and stations?** OpenGTD is grid-only: towns and industries grow
on their own, and fuel is bought on the market.

**Where do I find the manual?** Main toolbar help menu > *Help & manuals* > *OpenGTD manual*, or the *?* button on
the Power Grid toolbar. The file is `docs/opengtd/MANUAL.md`.
