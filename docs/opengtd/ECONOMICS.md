# OpenGTD economics

OpenGTD prices every part of the power grid from typical public figures for the 2020s, in
pounds sterling. The game then scales all of them by **one factor**, so the relations
between them stay realistic: payback times, the share of fuel in revenue and O&M as a
share of capital cost. The constants are in `src/grid/grid_prices.h`. The formulas are in
`src/grid/grid.cpp` (construction) and `src/grid/grid_economy.cpp` (running costs and sales).

## Scale: 1 game pound = 100 real 2020s pounds

- **Price factor.** Game prices at the start of a game are real 2020s prices divided by
  100 (`GRID_PRICE_SCALE_DIV`).
  - About a factor 36 is UK consumer price inflation from 1950 to the 2020s. On its own,
    that factor gives "1950 prices".
  - The remaining factor of about 2.8 is a playability discount. With it, a first
    connection (two substations and 10 to 15 km of line) fits in OpenTTD's default
    maximum loan of £300,000.
  - The same factor applies to revenue, fuel and penalties, so no ratio changes.
- **Inflation.** Game money is anchored to `Price::BuildObject`. When OpenTTD inflation is
  on, all grid prices and the tariff grow with it. The construction cost difficulty setting
  scales them too (low ×0.75, high ×1.125).
- **Tile length.** One tile is 500 m (`GRID_TILE_LENGTH_M`), so a 10-tile span is 5 km.
  This length is used for line costs and for the km figures in the probe window.
- **Energy units.** These are the gameplay scales of DECISIONS.md 17, unchanged:
  - Towns draw 10 kW per inhabitant.
  - Power stations have 40 MW per 16 production levels.
  - One game tonne of fuel yields 300 MWh of electricity. A real tonne of coal yields
    about 2.4 MWh at 36 % efficiency, so a game tonne stands for about 125 real tonnes.

## Price table

"Real" is the typical 2020s figure the game uses. The game columns show a new game
(1950, inflation off, medium construction cost).

| Item | Real reference (2020s, £) | Game unit | Game price | O&M per year (share of capex) | Game O&M per month |
|---|---|---|---|---|---|
| Overhead line, 132 kV single circuit | 600k per km (public figures: 0.5–1M/km; 400 kV is about 2M/km) | per tile (0.5 km) | £3,000 | 1.5 % | £3.75 per tile |
| Pylon (angle/terminal tower, foundations) | 150k each | per pylon | £1,500 | 1.5 % | £1.88 |
| Substation, 132/33 kV, about 90 MVA (the game's only size) | 6M (33/11 kV primary of about 20 MVA: 1–2M; 400/132 kV supergrid: 15–30M) | each | £60,000 | 2 % | £100 |
| Onshore wind | 1.4M per MW (typical 1.2–1.6M) | 6 MW turbine | £84,000 | 3 % | £210 |
| Utility solar PV | 0.7M per MW (typical 0.5–0.9M) | 5 MW farm | £35,000 | 1.5 % | £43.75 |
| Battery, 4 h lithium-ion | 300k per MWh (≈ 1.2M per MW) | 20 MW / 80 MWh | £240,000 | 2.5 % | £500 |
| Coal plant fixed O&M | 30k per MW per year | per MW of capacity | — | — | £25 per MW (40 MW: £1,000) |
| Coal plant variable O&M (non-fuel) | 3 per MWh | per MWh generated | £0.03 | — | — |
| Demolition | 10 % of the build cost | — | — | — | — |

Demolition and removal at 10 % of the build cost are unchanged from the earlier economy.

### Fuel

| Fuel | Price | Heat content | Plant efficiency | Electricity per real tonne | Fuel cost per MWh(e) |
|---|---|---|---|---|---|
| Steam coal | £80 per t | 24 GJ/t | 36 % | 2.4 MWh | **£33** |
| Heavy fuel oil (reference) | £450 per t | 41 GJ/t | 36 % | 4.1 MWh | £110 |

Power stations burn their fuel stock first. That stock is coal or oil delivered by vehicles
and counted at energy parity, and the grid does not pay for it. For the rest, the company
buys **coal on the market** at £33 per MWh(e). In the game that is £0.33 per MWh, or £100
per game tonne (300 MWh), down from £150.

### Sales and penalties

| Item | Real reference | Game (100 % tariff) |
|---|---|---|
| Standard tariff paid by towns | £120 per MWh (between wholesale, about £50–80/MWh, and UK retail, £200+/MWh, for a utility that generates, transmits and sells) | £1.20 per MWh (tariff adjustable from 50 % to 300 %) |
| Value of lost load (VoLL, reference only) | about £17,000 per MWh (UK regulator estimates) | — |
| Blackout penalty, per MWh a supplied town does not get | £400 per MWh: regulated customer compensation, about 3× the tariff and 2–3 % of VoLL | £4 per MWh |

The penalty is a compensation payment, not the full VoLL. At the full VoLL, a single hour
without power would cost as much as about 140 hours of sales. A town substation built
before its line would then ruin a company within days.

## Finance window

The grid ledger settles every day into the normal OpenTTD expense categories. Their labels
are renamed for the grid, because the player builds no transport (DECISIONS.md 28).

| Grid ledger | Expense category | Shown as |
|---|---|---|
| Electricity sales | Train revenue | Revenue: **Electricity Sales** |
| Market fuel | Train running costs | Operating expenses: **Fuel** |
| Blackout penalties | Road vehicle running costs | Operating expenses: **Blackout Penalties** |
| Maintenance (structures, lines, plant O&M) | Property maintenance | Operating expenses: **Infrastructure** |
| Building structures and lines | Construction | Capital expenses: **Construction** |

Sales and running costs now count as income and expenses in OpenTTD's company graphs
(income, operating profit and performance). They used to be booked as "Other", which the
graphs ignore.

## Worked example: a first connection

A town of about 1,000 inhabitants is supplied from a 40 MW coal station 30 tiles (15 km)
away.

- **Build:** 2 substations (£120k), 30 tiles of line (£90k) and 3 pylons (£4.5k), about
  £215k in total. This fits in the £300k maximum loan.
- **Sales:** 10 MW peak, about 7.9 MW on average, is 69 GWh a year. At £1.20 per MWh that
  is about £83k a year.
- **Costs:**
  - fuel: 69 GWh × £0.33 = £23k
  - plant O&M: £12k fixed plus £2k variable
  - grid O&M: about £3.8k
  - loan interest: about £5k
- **Result:** about £35k a year, a payback of about 6 years. Towns grow with reliable power
  (DECISIONS.md 28), so sales rise over time.

A wind turbine earns its keep only by saving fuel. A 6 MW turbine saves about
£5.7k of coal a year and costs £2.5k in O&M, so it pays off slowly at coal prices. It pays
when thermal capacity is short and the wind energy would otherwise be unserved. That
matches the real merit order.

The headless playability run (`tests/headless/econ`) measures the real numbers of a game.
The results are in DECISIONS.md 31.
