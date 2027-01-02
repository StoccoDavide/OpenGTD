# OpenGTD demand model

How much electricity towns and industries ask for, how it changes over the decades, and
what the CO2 price, CO2 targets and the reliability regulator do. All numbers are integer
tables in the game code (`src/grid/grid_demand.cpp`, `grid_carbon.cpp`, `grid_regulator.cpp`),
interpolated linearly by month between the listed years, so every client computes exactly
the same demand. The console command `gtd_demand <year> <month> [<climate>]` prints the
curve of any month.

## 1. Towns: demand per inhabitant by era

The demand of a town in an hour is

    demand (MW) = population / 100 * curve(year, month, hour)

`population / 100` MW (10 kW per inhabitant) is the 1950 peak, the value the game was
calibrated with; `curve` is 1.0 at the 1950 evening peak. The curve is the sum of six
components:

    curve = sum over components: weight(year) * season(month, climate) * profile(hour)

### Weights (permille of the 1950 peak)

| Year | Lighting and basics | Appliances | Electric heating | Air conditioning | Electric vehicles | Heat pumps | Industry (per unit of production) |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 1950 | 1000 | 0 | 0 | 0 | 0 | 0 | 1000 |
| 1955 | 1000 | 0 | 0 | 0 | 0 | 0 | 1000 |
| 1960 | 1050 | 200 | 50 | 0 | 0 | 0 | 1100 |
| 1970 | 1100 | 450 | 250 | 50 | 0 | 0 | 1250 |
| 1980 | 1100 | 650 | 350 | 120 | 0 | 0 | 1350 |
| 1990 | 1050 | 800 | 350 | 200 | 0 | 0 | 1400 |
| 2000 | 1000 | 900 | 350 | 300 | 0 | 20 | 1450 |
| 2010 | 900 | 950 | 300 | 350 | 10 | 50 | 1500 |
| 2015 | 850 | 975 | 275 | 375 | 40 | 100 | 1520 |
| 2020 | 800 | 1000 | 250 | 400 | 100 | 150 | 1550 |
| 2030 | 750 | 1000 | 200 | 450 | 350 | 300 | 1600 |
| 2040 | 700 | 1000 | 150 | 500 | 600 | 450 | 1650 |
| 2050 | 700 | 1000 | 100 | 550 | 800 | 550 | 1700 |

Before 1950 the 1950 values apply, after 2050 the 2050 values. From 1950 to January 1955
the curve is flat and equals the original curve exactly (unit test `GridDemand - 1950 to
January 1955 reproduce the original curve exactly`), so scenarios and tutorials set in 1950
play as before.

What the components stand for:

- **Lighting and basics**: lighting, cooking, radios; morning and evening peaks. It falls
  after 1990 with efficient lamps (CFL, then LED).
- **Appliances**: refrigerators, washing machines, television, then computers; a broad load
  over the day with an evening maximum.
- **Electric heating**: resistive heaters and night storage heaters, spread in the 1960s to
  1980s; only in the cold months. Night storage heaters keep the night load high.
- **Air conditioning**: from the 1970s, summer afternoons.
- **Electric vehicles**: from about 2010, charging after work and overnight.
- **Heat pumps**: from about 2000, replacing resistive heating; a flatter winter load.

### Daily profiles (permille of the component's own peak, hours 0 to 23)

| Hour | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 | 13 | 14 | 15 | 16 | 17 | 18 | 19 | 20 | 21 | 22 | 23 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Lighting | 600 | 560 | 540 | 530 | 540 | 600 | 720 | 850 | 900 | 880 | 860 | 850 | 850 | 840 | 830 | 840 | 880 | 950 | 1000 | 980 | 920 | 820 | 720 | 650 |
| Appliances | 450 | 420 | 400 | 400 | 420 | 500 | 650 | 800 | 850 | 850 | 850 | 850 | 850 | 850 | 850 | 850 | 880 | 950 | 1000 | 980 | 900 | 750 | 600 | 500 |
| Heating | 700 | 700 | 700 | 700 | 750 | 850 | 1000 | 1000 | 900 | 800 | 750 | 700 | 700 | 700 | 700 | 750 | 850 | 950 | 1000 | 950 | 900 | 850 | 800 | 750 |
| Air conditioning | 300 | 250 | 220 | 200 | 200 | 220 | 250 | 300 | 400 | 500 | 650 | 800 | 900 | 980 | 1000 | 1000 | 950 | 850 | 750 | 650 | 550 | 450 | 400 | 350 |
| Electric vehicles | 850 | 750 | 600 | 450 | 300 | 200 | 120 | 80 | 60 | 60 | 60 | 60 | 60 | 60 | 80 | 100 | 100 | 150 | 300 | 550 | 800 | 1000 | 1000 | 950 |
| Heat pumps | 800 | 780 | 760 | 760 | 800 | 900 | 1000 | 950 | 850 | 750 | 700 | 650 | 650 | 650 | 650 | 700 | 800 | 900 | 950 | 950 | 900 | 880 | 850 | 820 |

### Seasons (permille, January to December, temperate climate)

| Month | Jan | Feb | Mar | Apr | May | Jun | Jul | Aug | Sep | Oct | Nov | Dec |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Electric heating | 1600 | 1500 | 1200 | 700 | 200 | 0 | 0 | 0 | 150 | 600 | 1100 | 1500 |
| Air conditioning | 0 | 0 | 0 | 100 | 400 | 900 | 1300 | 1200 | 600 | 100 | 0 | 0 |
| Heat pumps | 1500 | 1400 | 1150 | 800 | 450 | 300 | 300 | 300 | 450 | 800 | 1150 | 1450 |

Lighting, appliances and vehicles have no seasonal factor (1000). The climate multiplies
heating and heat pumps by 1.0 (temperate, toyland), 1.5 (sub-arctic) or 0.1 (sub-tropical),
and air conditioning by 1.0, 0.3 or 2.5.

### Resulting curves (measured with `gtd_demand`, per inhabitant, 1950 peak = 1000)

| Month | Climate | Peak | Peak hour | Daily average |
|---|---|---:|---:|---:|
| January 1950 | temperate | 1000 | 18:00 | 780 |
| January 2020 | temperate | 2444 | 18:00 | 1891 |
| January 2050 | temperate | 3070 | 20:00 | 2359 |
| July 2050 | sub-tropical | 3317 | 15:00 | 2553 |

So the player sees, for the same town, a 1950 grid with evening peaks from lighting; from
the 1960s a growing base load and winter peaks (electric heating); summer afternoon peaks
from air conditioning, strongest in the sub-tropical climate; after 2015 the evening peak
moves later and the night fills up with vehicle charging; heat pumps raise the winter again.

## 2. Industries

Every industry except power stations is a load when one of the player's substations is
within 6 tiles of the industry (the closest substation supplies it, like towns). Its demand is

    demand (MW) = type demand * production level / 16 * power factor * industry era factor

with a flat profile over the day. Type demand at the default production level in 1950 (MW):

| Industry | MW | Industry | MW | Industry | MW |
|---|---:|---|---:|---|---:|
| Coal mine | 4.0 | Steel mill | 12.0 | Food processing plant | 4.0 |
| Sawmill | 4.0 | Farm | 1.0 | Paper mill | 6.0 |
| Forest | 1.0 | Copper ore mine | 5.0 | Gold mine | 4.0 |
| Oil refinery | 8.0 | Oil wells | 1.0 | Bank | 1.0 |
| Oil rig | 2.0 | Iron ore mine | 4.0 | Diamond mine | 5.0 |
| Factory | 6.0 | Printing works | 3.0 | Water supply | 3.0 |
| Lumber mill | 3.0 | Water tower, plantations, toyland farms and shops | 1.0 | Toyland factories | 4.0 |

NewGRF industries use the industry they replace, else 5 MW (processing), 4 MW
(extractive) or 1 MW (other).

**Power factor** (saved per industry, 50% to 200%, starts at 100%). At the end of each month:

| Supply last month | Change of the power factor |
|---|---|
| at least 98% of its energy served | +2.5 points (40 months from 100% to 200%) |
| 80% to 98% served | unchanged |
| connected, less than 80% served | -2 points |
| not connected | -0.5 points |

The power factor multiplies the cargo the industry produces (`ProduceIndustryGoods`) and
its demand, so a supplied industry grows and asks for more power. In OpenTTD's own random
production changes a supplied industry counts as served: its share of served power is used
in place of the transported share when that is higher. Industries with the NewGRF flags
"no production increase/decrease" keep their factor in that direction. The industry window
shows supplier, demand, served share, the power factor and its trend.

## 3. CO2 and the carbon price

Each hour every plant with an owner adds `output (MWh) * intensity` to the owner's CO2 of
the month. Intensities (`GridPlantCO2Intensity`) are the direct CO2 of the plant's
technology in the plant table: map power stations and coal 0.95 t/MWh, oil 0.80, open cycle
gas 0.65, combined cycle 0.38, everything else 0 (nuclear, hydro, wind, solar, batteries and
pumped hydro; storage does not count as generation in the intensity either).

From January 2005 the CO2 is also paid for: `carbon price * CO2` is booked in the ledger
category "Carbon price". The price is given relative to the standard electricity price of
one MWh (tariff 100% of the price table, `GridReferencePrice`: £150 in 2020s money, £3.75 in
1950), so it follows inflation and the price table:

| Year | 2005 | 2007 | 2012 | 2018 | 2022 | 2030 | 2040 | 2050 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Price of 1 t CO2, permille of 1 MWh | 200 | 40 | 80 | 200 | 560 | 800 | 1040 | 1280 |

(None before 2005; interpolated by month; the history loosely follows the EU emissions
trading scheme: about 30 pounds (2020s) per tonne in 2005 and 2018, 84 in 2022, 120 in 2030.)
The carbon price of a plant's CO2 is part of its cost in the merit order (decision 69), so
from 2005 gas runs before coal as the price rises.

### CO2 targets

| Announced (January) | Checked (January) | Highest CO2 intensity over the 12 months before |
|---:|---:|---:|
| 1990 | 2005 | 800 kg/MWh |
| 2005 | 2020 | 550 kg/MWh |
| 2020 | 2035 | 250 kg/MWh |
| 2035 | 2050 | 50 kg/MWh |

An announcement is a news item and a goal for every company (Goals window) with the
company's current 12-month intensity as progress; at the deadline the goal is completed or
marked missed, with a news item for the local company. Intensity = CO2 / generation of all
non-storage plants. A game started after a deadline skips that target.

## 4. Reliability regulator

Each month the regulator looks at every company that supplies towns, over the rolling 12 months
that end with the month (decision 86; a company younger than a year has its months scaled up to
a year):

- **Energy not supplied** (ENS): the energy the company compensates its supplied towns for
  (substations not yet connected to generation do not count), less the **excused** energy:
  load shed in an hour whose only disturbance was a unit trip, on an island whose load was
  fully served after the trip (N-1). Expressed as **customer minutes lost** per customer and
  year: ENS / demand x 525,600.
- **Frequency events**: under-frequency load shedding events and island collapses of the
  company's grid, less the excused ones.

Standards:

| From | Customer minutes lost per customer and year | Frequency events in 12 months | Price cap |
|---:|---:|---:|---:|
| 1950 | 1,440 | 12 | 150% |
| 1970 | 600 | 8 | 145% |
| 1990 | 240 | 4 | 140% |
| 2010 | 90 | 2 | 135% |
| 2030 | 60 | 1 | 130% |

(Minutes are interpolated between the years; events and caps change at the years.) The minutes
are a yearly **budget** of ENS: budget MWh = the year's demand x minutes / 525,600.

- ENS within what is left of the budget (the budget less the ENS of the 11 months before) is not
  fined;
- ENS beyond it is fined at 2 x the compensation per MWh (about 5 % of the value of lost load),
  at most 50 % of the month's revenue at the standard tariff;
- with more frequency events in 12 months than allowed, all ENS of the month is fined;
- a month without ENS earns a bonus of 3 % of its revenue times the unused share of the budget.

From 1990 the regulator also pays a **capacity payment** for firm reserve (decision 87): £60,000
per MW and year (2020s pounds) for the company's firm capacity (fuel burning plants, hydro and
batteries that reach a customer) above the year's peak demand of its towns and industries, up to
the larger of its largest unit and 20 % of the peak.

The regulator caps the average tariff of a month (table above; revenue above the cap is clawed
back with a 20 % surcharge), reviews the licence every year ending in 0 (an average tariff above
110 % since the last review cuts the company's cap by half the excess, at most 30 points, until
the next review; decision 88) and revokes the supply licence after 12 months in which less than
80 % of the demand was served (a better month clears one; a warning at 6), or when the company
stays insolvent (decisions 71 and 72).

The net amount is booked in the ledger category "Regulator". A news item tells the local
company when the verdict changes (fine or bonus); another announces each new standard. The
overview window shows the standard, the verdict over 12 months, the excused energy and the
capacity payment; the statistics window has a page "Customer minutes lost".

## 5. Sandbox scores

- **Company value**: OpenTTD's company value.
- **Reliability**: demand served over the last 12 months.
- **Town growth**: growth of the population of the supplied towns over the last 12 months.

They are shown in the overview window and in three league tables ("Power companies: ...",
opened from the league table menu), updated monthly.
