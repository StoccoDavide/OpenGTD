# OpenGTD economics

OpenGTD is **historic with a 1950 start**. All grid prices are in one table,
`_grid_price_table` in `src/grid/grid_prices.h`. Each row holds a typical public figure for
the 2020s in pounds sterling, plus the annual O&M share for capital items. The game deflates
every row to 1950 pounds with **one deflator, 40**. UK retail prices rose roughly 36 to 40
times between 1950 and the 2020s.

From the start of the game, OpenTTD's own inflation applies (when it is switched on), and so
does its construction cost setting. Both work through `Price::BuildObject`. Fuel is bought on
a market whose real prices change by year.

Because one factor scales construction, O&M, fuel, the tariff and the penalties alike, every
ratio between them matches the reference figures. That covers payback times, the fuel share
of revenue and O&M as a share of capex.

To add a plant type or a line type, add a `GridPriceItem` and a row to the table. A
`static_assert` checks that the rows stay in order.

- **Tile length.** One tile is 500 m (`GRID_TILE_LENGTH_M`), so a 10-tile span is 5 km. This
  length sets the line cost per tile and the km shown by the probe.
- **Energy units.** These are the gameplay scales of decision 17 and are unchanged:
  - Towns draw 10 kW per inhabitant.
  - Power stations have 40 MW per 16 production levels.
  - One game tonne of fuel yields 300 MWh of electricity. A real tonne of coal gives about
    1.7 MWh at 1950 efficiency, or 2.6 MWh today, so a game tonne stands for 100 to 180 real
    tonnes.

## Price table

The game price applies at the start of a game in 1950, at **Medium** construction cost, before
any inflation. **The default construction cost setting of a new game is Low**, which multiplies
every grid amount by 0.75: construction, maintenance, fuel, the tariff, penalties, the carbon
price and interconnector prices alike (they all follow `Price::BuildObject`), so every ratio
between them is the same; only the loan and its interest are not scaled. For example a standard
line tile costs £2,343 and the standard tariff is £2.81/MWh at Low. The balance measurements
(BALANCE.md) use the default Low setting.

| Item (row) | Reference (2020s, £) | Game unit | Game price (1950 £) | O&M per year (share of capex) | Game O&M per month |
|---|---|---|---|---|---|
| Line, standard (`LineTile`) | The standard (132 kV) line keeps the 66 kV price of 250k per km (public figures 66 kV 0.2–0.35M/km; 132 kV 0.5–1M/km; 400 kV about 2M/km); the other line types scale it by the real ratios (light 33 kV 0.4 x, heavy 400 kV double circuit 4 x, cable 6.4 x; DECISIONS 73) | per tile (0.5 km) | £3,125 | 1.5 % | £3.91 per tile |
| Pylon (`Pylon`) | 66 kV angle or terminal tower with foundations, 60k | each | £1,500 | 1.5 % | £1.88 |
| Substation (`Substation`) | 66/11 kV primary, 2 × 30 MVA, 2.4M (33/11 kV about 20 MVA: 1–2M; 132/33 kV: 4–8M; 400/132 kV: 15–30M) | each | £60,000 | 2 % | £100 |
| Wind turbine (`WindTurbine`) | onshore wind 1.4M per MW × 6 MW | each | £210,000 | 3 % | £525 |
| Solar farm (`SolarFarm`) | utility PV 0.7M per MW × 5 MW | each | £87,500 | 1.5 % | £109 |
| Battery (`Battery`) | 4-hour Li-ion, 300k per MWh × 80 MWh | each | £600,000 | 2.5 % | £1,250 |
| Phase shifter (`PhaseShifter`) | 66 kV phase-shifting transformer with bay, 4M | per line | £100,000 | 2 % | £167 |
| Thermal fixed O&M (`ThermalFixedOM`) | coal plant, 30k per MW per year | per MW of capacity | — | — | £62.50 per MW (40 MW: £2,500) |
| Thermal variable O&M (`ThermalVariableOM`) | 3 per MWh, not counting fuel | per MWh | £0.075 | — | — |
| Tariff (`Tariff`) | 150 per MWh: a blended retail price without VAT and levies for a utility that generates, transmits and sells (wholesale 50–100, domestic retail 250+); in 1950 it is the real post-war price of about 1d per kWh (decision 69) | per MWh | £3.75 at 100 % (adjustable 50–300 %) | — | — |
| Blackout penalty (`Penalty`) | 400 per MWh not delivered to a supplied town: regulated customer compensation, about 2.7× the tariff | per MWh | £10 | — | — |
| Interconnector (`InterconnectorMW`) | AC tie to the neighbouring grid (transformers, bays, reinforcement), 128k per MW of transfer capacity; subsea HVDC links cost about 1M per MW | per MW | £3,200 (100 MW: £320,000; 250 MW: £800,000; 500 MW: £1,600,000) | 2 % | £5.33 per MW |
| Capacity payment (`CapacityPayment`) | firm reserve above the peak demand, 60k per MW and year (British capacity market auctions about 20k–75k); paid from 1990, see MANUAL section 12 and DECISIONS 87 | per MW and year | £1,500 (paid monthly) | — | £125 per MW |
| Community fund (`CommunityFund`) | local benefit fund of a town, 100 per inhabitant (at least as for 500), like the community benefits of new transmission lines; DECISIONS 85 | per inhabitant | £2.50 (a town of 1,000: £2,500) | — | — |
| Regulator fine (no row) | energy not supplied beyond the regulator's yearly budget: 2 × the blackout penalty, 800 per MWh, about 5 % of the value of lost load; DECISIONS 86 | per MWh | £20 | — | — |
| Value of lost load (reference only) | about 17,000 per MWh (UK regulator estimates) | — | — | — | — |

- **Demolition** costs 10 % of the build cost.
- **Wind, solar and batteries** are priced at 2020s costs in these rows. They unlock in 1980,
  2000 and 2010 (plant table), and in free play their build price follows a learning curve
  (`_grid_learning` in `grid_plant_types.cpp`, decision 69): wind 4× the row in 1980, 2× in
  1990, 1.5× in 2000, 1.2× in 2010; solar 8× until 2000, 4× in 2010, 1.6× in 2015, 1.1× in
  2020; batteries 4× until 2010, 2× in 2015, 1.2× in 2020; the row price from 2023. Their O&M
  stays the row's share of the 2020s price. Their capex in the plant table equals these rows
  (a `static_assert` checks it), and the Plant picker shows the price of the current year.

### Player-built power stations

The technology data (capacity, fuel, efficiency, CO2, ramps, siting, unlock years) is in the
plant table, `_grid_plant_types` in `src/grid/grid_plant_types.cpp`. Its money columns are on
the same scale as the price table: the 2020s reference divided by 40. Build cost is capex per
MW × capacity; fixed O&M per MW and year is charged monthly as infrastructure.

| Technology | MW | Reference capex (2020s £ per MW) | Game capex per MW | Game build price (1950 £) | Reference fixed O&M (per MW·year) | Game O&M per year |
|---|---|---|---|---|---|---|
| Coal | 30 | 2.0M | £50,000 | £1,500,000 | 30k (as `ThermalFixedOM`) | £22,500 |
| Oil | 20 | 1.6M | £40,000 | £800,000 | 25k | £12,500 |
| Gas turbine (open cycle) | 25 | 0.8M | £20,000 | £500,000 | 15k | £9,375 |
| Combined cycle gas | 40 | 1.0M | £25,000 | £1,000,000 | 20k | £20,000 |
| Hydro (reservoir) | 20 | 3.0M | £75,000 | £1,500,000 | 40k | £20,000 |
| Nuclear | 150 | 6.0M | £150,000 | £22,500,000 | 100k | £375,000 |
| Pumped hydro | 40 (320 MWh) | 2.0M | £50,000 | £2,000,000 | 20k | £20,000 |
| Wind, solar, battery | 6, 5, 20 | price table rows | £35,000, £17,500, £30,000 | £210,000, £87,500, £600,000 | price table O&M | price table O&M |

Map power station industries are bought by the first substation that reaches them, at
their book value: 50 % of a new coal plant of the same capacity when new (£25,000 per MW, a
40 MW station £1M), minus 1/40 of that per year of age, at least 25 % (decision 73). They pay
`ThermalFixedOM` per MW. All fuel burning plants pay `ThermalVariableOM` per MWh.
- **Historic check.** The 1950 tariff of £3.75/MWh is close to the real post-war UK domestic
  price of about 1d per kWh, which is £4.2/MWh.

### Fuel market

Thermal plants first burn the fuel stock that vehicles deliver. They buy the rest on the
market. The real cost per MWh of electricity is:

    fuel price per tonne × price index(year) / (heat content / 3.6 × efficiency(year))

The reference fuel prices are:

- steam coal: £80 per tonne, 24 GJ/t (£12 per MWh of heat)
- heavy fuel oil: £450 per tonne, 41 GJ/t (£39.5 per MWh of heat)
- natural gas: £240 per tonne, 50 GJ/t (£17.3 per MWh of heat, about 50p per therm)
- nuclear fuel: £1,500 per kg of fuel, 3,900 GJ/kg at 45 GWd/t burn-up (£1.4 per MWh of heat)

Map power stations and player-built coal and oil plants use the efficiency of the average new
steam plant of the year (below), capped by the technology's efficiency (coal 36 %, oil 33 %).
Gas turbines (30 %), combined cycle (52 %) and nuclear (33 %) use the value of the plant table.
The plant's marginal cost in the merit order is this fuel cost plus, from 2005, the carbon
price times the direct CO2 of its technology (`GridPlantMarginalCost`, decision 69). Gas and nuclear
fuel have their own indices (gas dear before North Sea gas, cheap in the 1970s and 1990s,
400 % in 2022; nuclear fuel dear in the early years, then following the uranium booms):

| Year | 1950 | 1960 | 1970 | 1974 | 1980 | 1986 | 1999 | 2008 | 2015 | 2020 | 2022 | 2025 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Gas index | 150 % | 130 % | 60 % | 80 % | 110 % | 90 % | 50 % | 130 % | 90 % | 60 % | 400 % | 180 % |
| Nuclear fuel index | 300 % | 250 % | 120 % | 150 % | 200 % | 100 % | 60 % | 150 % | 80 % | 80 % | 100 % | 120 % |

The price indices and the efficiency of the average plant are set at key years and
interpolated linearly between them (`_grid_fuel_years`). The figures are approximate real
price history in constant money:

| Year | Coal index | Oil index | Plant efficiency | Coal, £/MWh (2020s money) | Coal in game, £/MWh |
|---|---|---|---|---|---|
| 1950 | 100 % | 35 % | 25 % | 48 | 1.20 |
| 1960 | 100 % | 30 % | 30 % | 40 | 1.00 |
| 1970 | 90 % | 30 % | 34 % | 32 | 0.79 |
| 1974 (oil crisis) | 130 % | 110 % | 34.5 % | 45 | 1.13 |
| 1980 | 140 % | 200 % | 35 % | 48 | 1.20 |
| 1986 | 110 % | 60 % | 35.5 % | 37 | 0.93 |
| 1999 | 60 % | 50 % | 37 % | 19 | 0.49 |
| 2008 | 160 % | 150 % | 38 % | 51 | 1.26 |
| 2015 | 70 % | 80 % | 38.5 % | 22 | 0.55 |
| 2020 | 70 % | 60 % | 39 % | 22 | 0.54 |
| 2022 | 250 % | 130 % | 39 % | 77 | 1.92 |
| 2025 and later | 120 % | 100 % | 39 % | 37 | 0.92 |

All game prices above are before OpenTTD inflation.

- **Local fuel.** A power station with a coal mine or an oil well (any industry that produces
  coal or oil) within 24 tiles gets that fuel at **60 % of the market price**, with no
  transport to build (user decision 9). It burns whichever of market coal, local coal and
  local oil is cheapest. In 1950, local coal costs £0.72/MWh in the game. A player-built coal
  plant gets the discount near a coal mine, an oil plant near an oil well (within 24 tiles of
  the plant tile).

### Neighbouring grid market

The market price of the interconnectors follows the reference cost of coal generation of the
year: the coal bought by the average new steam plant (no local discount) plus, from 2005, the
carbon price of its CO2 (0.95 t per MWh; the neighbouring grids pay it too): 1.8 × that cost × a daily profile (0.40 at night
to 1.40 at the evening peak), a seasonal factor (0.88 to 1.2), a yearly factor (0.85 to 1.15)
and a daily variation (0.9 to 1.1). So it is below the fuel cost of a coal plant at night and
above it by day, in every year. Imports are booked as fuel, exports as sales.

Imports pay a **scarcity factor** on that price by the share of the island's demand they
carry: 1.0 up to 20 %, 1.25 at 40 %, 1.7 at 60 %, 2.3 at 80 %, 3.0 at 100 % (linear between).
Every interconnector also pays a **capacity fee** of £20,000 per MW and year (2020s pounds,
£500 per MW and year in 1950), like a transmission use-of-system charge (decision 76).
Measured in 1990 (test `rules_import`): a town of about 630 inhabitants supplied only through a
100 MW link sold £280k and paid £328k for imports and £45k maintenance and fees in its first
year, an operating loss of about £90k (at *Low* construction cost, the test default); at the market
price alone the imports would have cost about £110k and the year would have made about £125k.

## Finance window

The grid ledger settles every day into OpenTTD's expense categories. Their labels are
renamed for the grid, because the player builds no transport.

| Grid ledger | Expense category | Shown as |
|---|---|---|
| Electricity sales | Train revenue | Revenue: **Electricity Sales** |
| Market fuel | Train running costs | Operating expenses: **Fuel** |
| Blackout penalties | Road vehicle running costs | Operating expenses: **Blackout Penalties** |
| Carbon price (from 2005) | Aircraft running costs | Operating expenses: **Carbon Price** |
| Regulator fines, bonuses, price cap clawback and capacity payments | Ship running costs | Operating expenses: **Regulator** (a bonus or payment is negative) |
| Maintenance (structures, lines, plant O&M) | Property maintenance | Operating expenses: **Infrastructure** |
| Building structures and lines | Construction | Capital expenses: **Construction** |

Sales and running costs count in OpenTTD's income, operating profit and performance graphs.
Before, they were booked as "Other", which the graphs ignore.

## Worked example (1950)

A town of about 1,000 inhabitants is supplied from a 40 MW coal station 30 tiles (15 km)
away.

- **Build:** 2 substations (£120k), 30 tiles of line (£94k) and 3 pylons (£4.5k), about
  £218k, plus the power station at its book value (new: £1M), about £1.22M in total. This
  needs about £1.2M of the £2M maximum loan (a new company starts with £100k).
- **Sales:** 10 MW peak, about 7.9 MW on average, is 69 GWh a year. At £3.75 per MWh that is
  about £259k a year.
- **Costs:**
  - fuel: 69 GWh × £1.20 = £83k
  - plant O&M: £30k fixed plus £5k variable
  - grid O&M: about £4k
  - loan interest: about £24k
- **Result:** about £112k a year, a payback of about 11 years (under 2 years before the
  station had a price, decision 73). A mine-mouth plant saves a further £33k a year.
- **Tariff:** at 150 % customers buy 85 % of the energy (revenue ×1.275, fuel ×0.85), at
  200 % 68 % (revenue ×1.36); price opposition rises to 20 % and 40 % and town growth slows.
  At 300 % they buy 40 % and the 1950 price cap of 200 % claws back the excess. Measured on
  the econ test grid (decision 72, profit after interest): 100 % £24k, 150 % £52k, 200 % £62k,
  300 % £12k a year.

**Building your own coal plant instead** (a map without a power station, test
`plants_starter`): a 30 MW coal plant costs £1.5M, with substations and line about £1.65M.
OpenTTD's default £300k maximum loan cannot pay for it, so OpenGTD's default maximum initial
loan is **£2,000,000** (decision 59): electricity utilities are capital intensive and were
financed by borrowing. At the default 2 % interest the full loan costs £40k a year. Taking over
a map power station stays the cheaper way to start: about half the price per MW.

The measured playability run is in `tests/headless/econ`, and its numbers are in DECISIONS.md.
Whole games of a scripted reasonable player in 1950, 1975, 2000 and 2020 are measured in
[BALANCE.md](BALANCE.md).
