# OpenGTD balance across eras

How the economy plays in free games started in 1950, 1975, 2000 and 2020, measured with a
scripted "reasonable player" in headless games, and the table changes made to meet the
targets below (decision 69 in dev/DECISIONS.md). All money is game money at the **default Low
construction cost** (0.75 times the 1950 prices of ECONOMICS.md; loans are not scaled), without
inflation.

## How it is measured

    tools/balance.sh <name> <start year> <seed> <years> <gtd_balance arguments>   # one game
    tools/balance_matrix.sh [years] [output directory]                            # all runs below
    BALANCE_LONG=1 BALANCE_TARIFFS="100 120 140 150 200" tools/balance_matrix.sh      # plus long games and the tariff sweep

The console command `gtd_balance <auto|coal|oil|ocgt|ccgt|hydro|nuclear> [demand permille]
[wind] [solar] [battery]` (tests only, not in multiplayer) plays the player of a new company
on a map without industries (`industry_density = 0`, so there are no map power stations to take
over and no industry loads):

1. It takes the maximum loan (£2,000,000).
2. It builds the era's best-value plant: `auto` is coal before 1990, combined cycle gas (CCGT)
   from 1990, plus two wind turbines from 2010 and two solar farms from 2020 (no battery: at
   the 2020 price a CCGT is the cheaper firm capacity, see the `battery_2020` run). It builds as
   many units as the largest town needs, as far as the money reaches (keeping about £400,000 for
   substations, lines and a reserve).
3. It supplies the largest town whose peak demand fits, then its neighbours within 40 tiles
   (closest first) up to 85 % of the firm capacity (thermal plants and batteries; `demand
   permille` changes the 85 %), with one substation per town connected by standard lines.
4. It repays the loan it did not use, keeping £200,000 (£100,000 before the outages of decision 72).

Every month `gtd_balance_report play` adds a unit of its first technology (or, when the money
does not reach, a cheaper peaking unit: an open cycle gas turbine, before 1955 an oil plant)
when the peak of its towns passes 95 % of its connected firm capacity **without its largest
unit** (N-1, decision 72; before: 90 % of all its capacity), borrowing within the maximum loan
and keeping £100,000 after the investment. A unit away from its substations gets its substation
and line first, and none is built when the line fails (the plant would be stranded, decision
71); only capacity whose substation reaches a customer counts as firm, and every January the
player retries the line to any stranded substation. Every January it repays the loan down to
£200,000. It keeps its tariff (100 %, or `BALANCE_TARIFF` set by `balance.sh`). Since
decision 89 it also **reinforces** its most loaded span when the flow at the daily peak (the
flow of the hour scaled by the demand curve) passes 90 % of the rating: a heavy line, or, where a
town refuses, a community fund for that town and then the heavy line or an underground cable;
and when no plant site is left near its grid, it pays the community fund of every supplied town
that refuses and searches again, then up to 48 tiles from its first plant (with a new
substation and line). Money is checked every month (the regression
check and the monthly minimum below); the tables show the February lines. `BALANCE_PLAY=0` runs a passive player that
never invests again.

The yearly line `GTD_BALANCE_YEAR` (printed in February, for the year before) logs money, loan,
sales, fuel, maintenance, penalties, carbon price, regulator, construction, interest, profit,
reliability (12 months), blackout minutes, frequency events, line trips, population of the
supplied towns, peak against firm capacity, generation, wind and solar energy and CO2.

Both test games also print the grid hash every month. `tools/run_headless_tests.sh` compares
the monthly hash, money and loan with `tests/fixtures/determinism_1950.hashes` and
`determinism_2020.hashes` (produced on macOS), so a platform or compiler whose simulation
differs fails there instead of desyncing multiplayer games (GCC and Clang once placed storms
differently: unspecified order of evaluation of function arguments). An intended change of the
simulation regenerates the references: `GTD_UPDATE_HASHES=1 sh tools/run_headless_tests.sh`.

## Targets

| Target | How it is checked |
|---|---|
| A reasonable first grid is affordable with the default loan | `gtd_balance` succeeds in 1950, 1975, 2000 and 2020 (both seeds) |
| It pays back within about 5-10 years | net cash (money - loan) back to 0 or more within 10 years ("payback year") |
| It stays solvent | money never below 0 ("lowest money") |
| Neglecting reliability is clearly worse | `neglect` (towns for 130 % of the capacity, no investment) and `passive` (85 %, no investment) against `auto` |
| Carbon prices make coal less attractive after about 2010, without bankrupting an existing fleet | merit order cost table below; `coal_2005`/`coal_2020` against `ccgt_2005`/`ccgt_2020` |
| Renewables become competitive in the 2010s-2020s | levelised cost table below; `wind_1990` and `auto_2020` |

The headless suite (`tools/run_headless_tests.sh`, "balance") checks the two ends in about 20 s:
the 1950 and 2020 `auto` starts (seed 4242, 5 years) build their grid, never have negative
money, serve at least 99 % of the demand and have an operating profit in year 5. The
`plants_merit` check builds coal and a combined cycle in 2030, when coal's fuel alone is cheaper,
and checks that the combined cycle runs first (carbon price in the merit order). Unit tests
check the fuel cost per MWh of every fuel in every year 1950-2050 and the stability of the
default governor of every plant size (decision 70).

## Results

### Round 3: the shipped economy after assessment 2 (decisions 85-89)

Rerun of the whole matrix on `main` with the merged determinism fix and this round's rules
(opposition memory, goodwill and community fund; regulator by energy not supplied over 12
months with N-1 unit trips excused; capacity payment from 1990; price caps 150-130 %; licence
review; the player reinforces lines and funds towns), plus the long games and a tariff sweep:

    BALANCE_LONG=1 BALANCE_TARIFFS="100 120 140 150 200" tools/balance_matrix.sh 10

| Run | Plant at start | Spent | Net cash (money - loan) at end | Lowest money | Payback year | Operating profit last year | Sales last year | Fuel | Carbon | Penalties | Regulator | Reliability last year | Population | Peak / firm MW |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| auto_1950_31337 | 1xcoal | 1345406 | -31779 | 217411 | never | 1093931 | 1636964 | 449952 | 0 | 2973 | -17720 | 99.9% | 6935 | 91 / 155 |
| auto_1950_4242 | 1xcoal | 1244250 | -135315 | 124685 | 1957 | 1262762 | 1884166 | 514951 | 0 | 4630 | -17113 | 99.9% | 8120 | 111 / 175 |
| auto_1975_31337 | 1xcoal | 1170000 | 572942 | 181650 | 1981 | 708655 | 1070481 | 296527 | 0 | 567 | -13395 | 100.0% | 3145 | 71 / 110 |
| auto_1975_4242 | 1xcoal | 1170000 | 847077 | 184332 | 1983 | 1504514 | 2238671 | 640288 | 0 | 1535 | -29459 | 100.0% | 6084 | 138 / 195 |
| auto_2000_31337 | 2xccgt | 1545000 | 7211699 | 277238 | 2002 | 1627477 | 2412590 | 664830 | 54464 | 164 | -57860 | 100.0% | 6059 | 139 / 210 |
| auto_2000_4242 | 2xccgt | 1690593 | 8564648 | 286074 | 2002 | 2180502 | 3150020 | 880210 | 72136 | 0 | -139500 | 100.0% | 7992 | 187 / 250 |
| auto_2020_31337 | 1xccgt +2w +2s | 1254374 | -1173498 | 96502 | never | 253879 | 785543 | 283736 | 211733 | 4449 | -41296 | 99.8% | 1813 | 46 / 130 |
| auto_2020_4242 | 1xccgt +2w +2s | 1326280 | -1068580 | 43119 | never | 296877 | 1069213 | 429991 | 320590 | 1636 | -68404 | 99.9% | 2802 | 71 / 155 |
| battery_2020 | 1xccgt +2w +2s +1b (REVOKED insolvent in 2021) | 1794374 | -2377207 | -377207 | never | -501421 | 1034047 | 124610 | 149866 | 652794 | 509474 | 80.9% | 3150 | 76 / 60 |
| ccgt_2000_15y | 2xccgt | 1690593 | 21619056 | 286074 | 2002 | 4641426 | 6555913 | 1391262 | 321342 | 9683 | -110960 | 99.9% | 15512 | 375 / 450 |
| ccgt_2005 | 2xccgt | 1690593 | 8925869 | 126022 | 2008 | 2212895 | 3148632 | 678582 | 156920 | 5171 | -61582 | 99.9% | 7966 | 186 / 250 |
| ccgt_2020 | 2xccgt (REVOKED insolvent in 2026) | 1690593 | -2002469 | -344411 | never | -2864 | 2360468 | 1110798 | 699289 | 139510 | 278373 | 97.8% | 5783 | 141 / 130 |
| coal_2000_15y | 1xcoal | 1253625 | 9728563 | 157214 | 2007 | 4242497 | 6631785 | 1235226 | 811122 | 4724 | -50441 | 100.0% | 15797 | 377 / 465 |
| coal_2005 | 1xcoal | 1253625 | -419913 | 164574 | never | 2219154 | 3563403 | 731424 | 421340 | 4489 | -42686 | 100.0% | 9085 | 221 / 280 |
| coal_2020 | 1xcoal (REVOKED insolvent in 2022) | 1253625 | -1948137 | -148137 | never | -252633 | 946405 | 475274 | 419963 | 74274 | 147846 | 97.1% | 2404 | 60 / 55 |
| long_1950_40y | 1xcoal | 1244250 | 135665704 | 124685 | 1957 | 13946340 | 19466949 | 4469982 | 0 | 19511 | -57458 | 100.0% | 49352 | 1175 / 1255 |
| long_1950_40y_31337 | 1xcoal | 1345406 | 142844509 | 217411 | 1960 | 14570685 | 20556086 | 4721484 | 0 | 28753 | 54711 | 99.9% | 50619 | 1186 / 1295 |
| long_1975_30y | 1xcoal | 1170000 | 61947015 | 184332 | 1983 | 5496897 | 7445881 | 1734778 | 0 | 885 | -195530 | 100.0% | 18587 | 449 / 495 |
| long_1990_35y | 2xccgt | 1545000 | 100364152 | 280610 | 1992 | 409363 | 11431926 | 8276117 | 2622804 | 0 | -429851 | 100.0% | 27127 | 694 / 810 |
| long_2020_30y | 1xccgt +2w +2s | 1326280 | 4688623 | 43119 | 2032 | 622829 | 5334834 | 2095323 | 2481945 | 272 | -126498 | 100.0% | 10977 | 333 / 395 |
| neglect_1950 | 1xcoal (REVOKED insolvent in 1952) | 1466435 | -1921386 | -241386 | never | -167135 | 671703 | 210894 | 0 | 223954 | 330585 | 88.9% | 4001 | 41 / 30 |
| neglect_2000 | 2xccgt (REVOKED insolvent in 2004) | 1663687 | -2405234 | -535234 | never | -733715 | 1709543 | 324310 | 0 | 1156662 | 854771 | 79.8% | 5325 | 136 / 80 |
| nuclear_1975 |  (FAIL) | 0 | -83267 | 156733 | never | -5100 | 0 | 0 | 0 | 0 | 0 | 100.0% | 0 | 0 / 0 |
| passive_1950 | 1xcoal (REVOKED insolvent in 1959) | 1244250 | -2050130 | -600130 | never | -384547 | 654587 | 180718 | 0 | 461752 | 327293 | 79.1% | 3507 | 45 / 30 |
| passive_2000 | 2xccgt | 1690593 | 1938249 | 288692 | 2002 | -63994 | 1630173 | 452042 | 37024 | 429308 | 671349 | 91.0% | 4317 | 103 / 80 |
| tariff_1950_20y_100 | 1xcoal | 1244250 | 9695737 | 124685 | 1957 | 4276522 | 5757466 | 1278319 | 0 | 339 | -125989 | 100.0% | 19523 | 371 / 445 |
| tariff_1950_20y_120 | 1xcoal | 1244250 | 14178930 | 194209 | 1957 | 3980941 | 5120235 | 946329 | 0 | 2227 | -54971 | 100.0% | 14709 | 264 / 310 |
| tariff_1950_20y_140 | 1xcoal | 1244250 | 11345012 | 224995 | 1956 | 2078797 | 2709972 | 430230 | 0 | 122 | 73232 | 100.0% | 7106 | 114 / 160 |
| tariff_1950_20y_150 | 1xcoal | 1244250 | 9530155 | 218671 | 1955 | 1601379 | 2441574 | 361672 | 0 | 226 | 356890 | 100.0% | 5820 | 94 / 160 |
| tariff_1950_20y_200 | 1xcoal | 1244250 | 3780549 | 213958 | 1959 | 754653 | 2000837 | 222091 | 0 | 330 | 941190 | 100.0% | 4649 | 59 / 110 |
| tariff_1990_20y_100 | 2xccgt | 1545000 | 38726126 | 280610 | 1992 | 4277223 | 6386960 | 1841059 | 124803 | 1623 | -150748 | 100.0% | 15901 | 368 / 450 |
| tariff_1990_20y_120 | 2xccgt | 1545000 | 36116566 | 295529 | 1991 | 3952938 | 5370973 | 1289331 | 87301 | 153 | -176497 | 100.0% | 11245 | 254 / 345 |
| tariff_1990_20y_140 | 2xccgt | 1545000 | 21507116 | 310240 | 1991 | 1571013 | 2482494 | 511033 | 34630 | 1266 | 260856 | 100.0% | 5263 | 106 / 185 |
| tariff_1990_20y_150 | 2xccgt | 1545000 | 19509739 | 287139 | 1991 | 1651392 | 2981854 | 572657 | 38808 | 0 | 611008 | 100.0% | 6018 | 120 / 185 |
| tariff_1990_20y_200 | 2xccgt | 1545000 | 9330192 | 197262 | 1992 | 411157 | 1333355 | 192024 | 13031 | 182 | 665395 | 100.0% | 2343 | 38 / 105 |
| wind_1990 | 1xccgt +2w | 1425000 | 2242368 | 197155 | 1995 | 869958 | 984269 | 103445 | 0 | 195 | -62653 | 100.0% | 2548 | 66 / 130 |

What the numbers say:

- **Long games no longer die.** Assessment 2 measured `long50` (1950, 40 years) revoked in
  1967 and `long90` (1990, 35 years) insolvent in 2020 with opposition at 100 % from 2004 and
  201 refused expansions. Now all five long games keep their licence and stay at 97.6-100 %
  reliability every year: `long_1950_40y` ends in 1990 with £136M net cash, 1,175 MW peak on
  1,255 MW firm (44 expansions, 3 reinforcements, 8 community funds; highest opposition 76.5 %,
  then won back); `long_1950_40y_31337` £143M; `long_1975_30y` £62M; `long_1990_35y` £100M
  (its last year is the 2022 gas price spike); `long_2020_30y` £4.7M, paid back in 2032.
- **The regulator no longer fines a good grid.** Every `auto` run has a negative regulator line
  in its last year (bonus, and capacity payment from 1990). The 1950 starts are still fined in
  their first years (`auto_1950_4242`: £26k, £8k, £45k, £15k and £13k in 1950-1954): the
  player is money-limited and not N-1 until 1952 (50 MW firm, a 30 MW largest unit, a 24-32 MW
  peak), and in 1953-1954 it is at the edge (40 MW without its largest unit for a 35-37 MW
  peak), so planned maintenance and a second outage overlap. This is the intended reserve
  signal; from 1955, with more units, it earns the bonus every year. In `auto_2020_4242` the regulator pays £7k-£68k a
  year (it was fined in 12 of 15 years, £1.12M in all, in assessment 2) and all 3-4 single unit
  trip events a year are excused.
- **2020 start.** `auto_2020_4242` operates at £280-300k a year from 2024 but is still at
  -£1.07M net cash after 10 years (it expands again in 2029); the 2022 gas price spike costs it
  about £0.55M in 2021-2023. It pays back in 2032 (`long_2020_30y`), about 12 years, with the
  capacity payment (£45k a year) and the regulator bonus. Without the 2022 spike the payback
  would be about 10 years. With seed 31337 (20 years, `BALANCE_TARIFF` unset) it pays back in
  2033, 13 years. The assessment's aim of about 10 years is not met for a 2020 start.
- **Neglect still loses.** `passive_1950`, `neglect_1950`, `neglect_2000` and the 2020 starts
  without reserve (`coal_2020`, `ccgt_2020`, `battery_2020`) lose their licence; `passive_2000`
  pays £671k to the regulator in its last year at 91 % reliability.
- **The best tariff is now 110-120 %, not the cap.** 20 years of the `auto` player at a fixed
  tariff (net cash at the end):

| Tariff | 1950, 20 years | 1990, 20 years | Population at the end (1950 / 1990) |
|---:|---:|---:|---:|
| 100 % | £9.7M | £38.7M | 19,523 / 15,901 |
| 110 % | £13.4M | **£40.3M** | (extra runs, `BALANCE_TARIFF=110`) |
| 120 % | **£14.2M** | £36.1M | 14,709 / 11,245 |
| 140 % | £11.3M | £21.5M | 7,106 / 5,263 |
| 150 % (1950 cap) | £9.5M | £19.5M | 5,820 / 6,018 |
| 200 % | £3.8M | £9.3M | 4,649 / 2,343 |

  A higher tariff earns more per MWh at first, but the towns grow much more slowly (a third of
  the population at 140 %), price opposition builds up and, from the first licence review, the
  cap falls. In assessment 2 the 200 % cap made 3.1 times the profit of 100 % in 1951.


Ten game years per run, seed 4242 unless the name says 31337. "Spent" is the first grid; net
cash is money minus loan at the end (a new company starts at 0: £100,000 money, £100,000 loan);
the payback year is the first year that ends with net cash of 0 or more; operating profit is
the last year before construction; "peak / firm MW" is the last year.

### Round 2: outages, line losses, voltage classes (assessment 1, decisions 71-73)

`tools/balance_matrix.sh 10` after forced outages, planned maintenance, line losses, the new
light and heavy lines and the stranded-plant fix, with the N-1 player described above:

| Run | Plant at start | Spent | Net cash (money - loan) at end | Lowest money | Payback year | Operating profit last year | Sales last year | Fuel | Carbon | Penalties | Regulator | Reliability last year | Population | Peak / firm MW |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| auto_1950_31337 | 1xcoal | 1345406 | 276904 | 217411 | 1958 | 1136662 | 1687907 | 463996 | 0 | 9464 | -30579 | 99.8% | 7170 | 98 / 155 |
| auto_1950_4242 | 1xcoal | 1244250 | -19007 | 218826 | 1958 | 1134792 | 1672167 | 454803 | 0 | 4562 | -42062 | 99.9% | 7445 | 99 / 150 |
| auto_1975_31337 | 1xcoal | 1170000 | -408057 | 122593 | 1982 | 1109795 | 1658396 | 456876 | 0 | 1891 | -25461 | 100.0% | 4296 | 111 / 170 |
| auto_1975_4242 | 1xcoal | 1170000 | -933831 | 93128 | never | 1342725 | 1975575 | 542405 | 0 | 1720 | -63517 | 100.0% | 5744 | 138 / 200 |
| auto_2000_31337 | 2xccgt | 1545000 | 5792872 | 272060 | 2003 | 1457034 | 2265798 | 635311 | 52005 | 5293 | 10570 | 99.9% | 5631 | 129 / 170 |
| auto_2000_4242 | 2xccgt | 1690593 | 8046481 | 277665 | 2002 | 2297106 | 3344792 | 936279 | 76730 | 1336 | -129641 | 100.0% | 8738 | 211 / 290 |
| auto_2020_31337 | 1xccgt +2w +2s | 1254374 | -1411074 | 148620 | never | 202312 | 745456 | 272658 | 203382 | 171 | -12466 | 100.0% | 1962 | 49 / 130 |
| auto_2020_4242 | 1xccgt +2w +2s | 1326280 | -1107237 | 118450 | never | 253715 | 871007 | 311240 | 232420 | 65 | -31336 | 100.0% | 2034 | 62 / 130 |
| battery_2020 | 1xccgt +2w +2s +1b | 1794374 | -10149071 | -8149071 | never | -1130657 | 1046112 | 378187 | 282435 | 1172087 | 94150 | 70.4% | 2995 | 81 / 60 |
| ccgt_2000_15y | 2xccgt | 1690593 | -3669204 | -3669204 | 2002 | -5161734 | 2995554 | 649436 | 149865 | 6823531 | 298680 | 53.9% | 13369 | 319 / 410 |
| ccgt_2005 | 2xccgt | 1690593 | 8939043 | 262488 | 2009 | 2743047 | 3808224 | 823896 | 190092 | 2716 | -136546 | 100.0% | 9029 | 222 / 290 |
| ccgt_2020 | 2xccgt | 1690593 | -4761132 | -3021132 | never | -1633445 | 2835284 | 1436188 | 1065631 | 1273722 | 512296 | 85.6% | 7627 | 200 / 130 |
| coal_2000_15y | 1xcoal | 1253625 | 12521195 | 191761 | 2003 | 2179539 | 5623430 | 1235188 | 650480 | 795535 | 506109 | 95.0% | 14378 | 330 / 285 |
| coal_2005 | 1xcoal | 1253625 | 1497414 | 111996 | 2011 | 1855244 | 3103297 | 765753 | 339959 | 3598 | -26936 | 100.0% | 8018 | 192 / 215 |
| coal_2020 | 1xcoal | 1253625 | -7160083 | -5380083 | never | -770725 | 1052211 | 453142 | 688214 | 346365 | 154371 | 89.0% | 3001 | 79 / 55 |
| neglect_1950 | 1xcoal | 1466435 | -2254229 | -574229 | never | -699107 | 694675 | 188530 | 0 | 1067851 | 62521 | 63.4% | 4626 | 61 / 30 |
| neglect_2000 | 2xccgt | 1663687 | -1894341 | -24341 | 2001 | -1399954 | 1821373 | 501930 | 41090 | 2385030 | 186213 | 67.1% | 6717 | 159 / 80 |
| nuclear_1975 |  (FAIL) | 0 | -83267 | 156733 | never | -5100 | 0 | 0 | 0 | 0 | 0 | 100.0% | 0 | 0 / 0 |
| passive_1950 | 1xcoal | 1244250 | -772523 | 218826 | never | -280197 | 674695 | 183115 | 0 | 649136 | 60723 | 73.5% | 3807 | 50 / 30 |
| passive_2000 | 2xccgt | 1690593 | 4059313 | 288692 | 2001 | 296153 | 1656995 | 459508 | 37643 | 590134 | 168571 | 88.2% | 5001 | 121 / 80 |
| wind_1990 | 1xccgt +2w | 1425000 | 2270273 | 95751 | 1995 | 637394 | 744808 | 80104 | 0 | 87 | -26250 | 100.0% | 1629 | 44 / 90 |

What changed against the table of round 1 below:
- **Every `auto` run stays solvent** (lowest money £93k-£278k) and keeps 99.8-100 % reliability
  although units fail: the N-1 player adds a unit (usually an open cycle gas turbine) as soon as the
  peak no longer fits without its largest unit. Without N-1 (the old 90 % rule on the new
  simulation, `auto_2020_4242`, measured before the false-collapse fix, which changes little in
  2020) the same grid fell to 97 % reliability with negative money in
  2023-2025 from penalties and regulator fines: reserve now has a value.
- **Reserve costs money.** A one-town grid needs about twice its peak in capacity (a 40 MW CCGT
  and 25 MW peakers for 35-60 MW). Net cash after 10 years is lower in every era (1950: £0.3M and
  -£0.02M against £1.0M and £2.0M; 2000: £5.8M and £8.0M against £6.3M and £10.2M). **Payback
  within 10 years is no longer met in 2020** (both seeds, net cash -£1.1M to -£1.4M, operating
  profit £0.2-0.25M a year) nor in `auto_1975_4242` (it ends just after buying a unit in its last
  year). For the economy work: a capacity payment, a higher tariff in the gas-and-carbon era, or
  interconnectors counted as reserve would restore it; the grid itself is reliable.
- **Line losses** on standard lines are small at these distances (`regress_losses`: 50 MW over
  40 tiles of standard line loses 0.23 MW, 0.5 %; 3 kW as a heavy line); they matter on long
  light lines (3 % for 40 MW over 10 tiles) and on long, loaded trunks.
- `coal_2005` now pays back (2011, firm 215 MW, 100 %): the player keeps its £100,000 reserve
  for investments (only the loan repayment keeps £200,000), so it can still afford the gas
  turbines it needs after the dear first coal unit; in round 1 it ended at 165 MW and 83 %.
- `neglect` and `passive` are as before or worse: neglect stays clearly the worst strategy.
- `ccgt_2000_15y`/`ccgt_2020` still outgrow their 200 MW standard lines (the scripted player never
  reinforces lines; see the limitation below).

A long game (`tools/balance.sh long90 1990 4242 25 auto`) shows the stranded-plant fix: before it,
1,125 MW of units (by 2008) were stranded beside a substation whose line had failed and
money fell to -£5.6M by 2015; after it, no unit is stranded and money is £12.6M in 2014. Both runs
stay at 210 MW connected from 1998 because from 2002 the towns oppose the company at 100 % and
refuse every new line (decision 71).

### Before (tables of 3b981c0, same player)

| Run | Plant at start | Spent | Net cash (money - loan) at end | Lowest money | Payback year | Operating profit last year | Sales last year | Fuel | Carbon | Penalties | Regulator | Reliability last year | Population | Peak / firm MW |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| auto_1950_31337 | 1xcoal | 1345406 | -1059887 | 20458 | never | 882161 | 2325092 | 993944 | 0 | 148795 | 123521 | 98.1% | 13441 | 183 / 205 |
| auto_1950_4242 | 1xcoal | 1244250 | -496654 | 109813 | 1958 | 1547242 | 2444159 | 854778 | 0 | 0 | -122208 | 100.0% | 14549 | 194 / 230 |
| auto_1975_31337 | 1xcoal | 1170000 | -168463 | 28641 | 1981 | 957340 | 1540322 | 528580 | 0 | 0 | -77017 | 100.0% | 5047 | 116 / 140 |
| auto_1975_4242 | 1xcoal | 1170000 | 549382 | 128158 | 1984 | 1725308 | 2813549 | 1025514 | 0 | 0 | -140677 | 100.0% | 8763 | 200 / 245 |
| auto_2000_31337 | 1xccgt | 1545000 | 3436660 | 165668 | 2002 | 1401802 | 2270843 | 781570 | 64168 | 0 | -113542 | 100.0% | 7721 | 187 / 240 |
| auto_2000_4242 | 1xccgt | 1690593 | 1213939 | 176845 | 2003 | -2347747 | 2761943 | 952449 | 78140 | 3630838 | 248575 | 71.7% | 11071 | 261 / 345 |
| auto_2020_31337 | 1xccgt +2w +2s | 1991250 | -8838648 | -6918648 | never | -1784951 | 2074867 | 1147298 | 852816 | 1414007 | 186738 | 83.0% | 6648 | 179 / 105 |
| auto_2020_4242 |  (FAIL) | 0 | -2904201 | -904201 | never | -99690 | 0 | 0 | 0 | 0 | 0 | 100.0% | 0 | 0 / 80 |
| battery_2020 |  (FAIL) | 0 | -29649907 | -27929907 | never | -5253994 | 2145185 | 1210964 | 899839 | 4459443 | 193067 | 61.6% | 9593 | 249 / 105 |
| ccgt_2000_15y | 1xccgt | 1690593 | -18759277 | -18759277 | 2003 | -5199710 | 2527328 | 673740 | 155449 | 6158421 | 227459 | 57.7% | 12787 | 305 / 345 |
| ccgt_2005 | 1xccgt | 1690593 | -6016204 | -6016204 | 2009 | -3745655 | 2702603 | 719979 | 166309 | 5041623 | 243235 | 64.1% | 12823 | 309 / 345 |
| ccgt_2020 | 1xccgt | 1690593 | -12140883 | -10680883 | never | -3143231 | 2044268 | 1189868 | 884248 | 2630390 | 183984 | 72.1% | 7981 | 215 / 105 |
| coal_2000_15y | 1xcoal | 1253625 | -32876777 | -31116777 | never | -5195788 | 2069486 | 815221 | 245210 | 5291134 | 186253 | 56.6% | 11002 | 259 / 165 |
| coal_2005 | 1xcoal | 1253625 | 134273 | 31840 | 2014 | 1908419 | 3983077 | 1558816 | 474715 | 130 | -199154 | 100.0% | 13071 | 319 / 310 |
| coal_2020 | 1xcoal | 1253625 | -17180618 | -15520618 | never | -3095571 | 1082895 | 621839 | 862985 | 2234669 | 97461 | 61.8% | 5045 | 131 / 55 |
| neglect_1950 | 1xcoal | 1466435 | -6931594 | -5351594 | never | -1334215 | 583469 | 200441 | 0 | 1463845 | 91922 | 57.1% | 5385 | 72 / 30 |
| neglect_2000 | 1xccgt | 1663687 | -792118 | 172117 | 2003 | -622295 | 1499074 | 515946 | 42265 | 1322159 | 134917 | 79.1% | 6215 | 143 / 80 |
| nuclear_1975 |  (FAIL) | 0 | -65100 | 74900 | never | -3100 | 0 | 0 | 0 | 0 | 0 | 100.0% | 0 | 0 / 0 |
| passive_1950 | 1xcoal | 1244250 | -6750229 | -5400229 | never | -1299131 | 591300 | 200441 | 0 | 1482190 | 53217 | 57.1% | 5471 | 73 / 30 |
| passive_2000 | 1xccgt | 1690593 | -712381 | 176845 | 2001 | -970131 | 1522239 | 523919 | 42914 | 1680870 | 137002 | 75.1% | 6358 | 152 / 80 |
| wind_1990 | 1xccgt +2w | 1860000 | -1749938 | -1749938 | 1995 | -680719 | 1567105 | 210888 | 0 | 1751605 | 141039 | 74.9% | 6174 | 157 / 185 |

### Round 1 (after the balance work; before outages and losses)

Rerun with `tools/balance_matrix.sh 10` after the interconnector price change and the merge of
main (dbb78ff): identical to the table below.

| Run | Plant at start | Spent | Net cash (money - loan) at end | Lowest money | Payback year | Operating profit last year | Sales last year | Fuel | Carbon | Penalties | Regulator | Reliability last year | Population | Peak / firm MW |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| auto_1950_31337 | 1xcoal | 1345406 | 1005026 | 124582 | 1959 | 1423962 | 1999218 | 542160 | 0 | 0 | -99961 | 100.0% | 8466 | 116 / 140 |
| auto_1950_4242 | 1xcoal | 1244250 | 2021915 | 128972 | 1957 | 1462606 | 2032146 | 551090 | 0 | 0 | -101607 | 100.0% | 8816 | 117 / 140 |
| auto_1975_31337 | 1xcoal | 1170000 | 1480818 | 86193 | 1983 | 831268 | 1166726 | 317296 | 0 | 0 | -58336 | 100.0% | 3147 | 72 / 90 |
| auto_1975_4242 | 1xcoal | 1170000 | 804283 | 135906 | 1982 | 1626296 | 2252526 | 612639 | 0 | 0 | -112626 | 100.0% | 6465 | 154 / 175 |
| auto_2000_31337 | 2xccgt | 1545000 | 6292774 | 185077 | 2001 | 1534875 | 2180107 | 600273 | 49163 | 0 | -109006 | 100.0% | 5089 | 123 / 160 |
| auto_2000_4242 | 2xccgt | 1690593 | 10246009 | 197664 | 2002 | 2384697 | 3385321 | 932118 | 76457 | 0 | -169266 | 100.0% | 8955 | 219 / 280 |
| auto_2020_31337 | 1xccgt +2w +2s | 1254374 | 551066 | 96989 | 2028 | 406810 | 1132343 | 410801 | 306823 | 0 | -56617 | 100.0% | 2420 | 66 / 80 |
| auto_2020_4242 | 1xccgt +2w +2s | 1326280 | -9081 | 93307 | never | 549856 | 1659761 | 623680 | 465728 | 0 | -82988 | 100.0% | 3640 | 90 / 120 |
| battery_2020 | 1xccgt +2w +2s +1b | 1794374 | -7804047 | -5924047 | never | -1727795 | 1080860 | 392987 | 293437 | 1807097 | 119899 | 61.5% | 3855 | 101 / 60 |
| ccgt_2000_15y | 2xccgt | 1690593 | 2732859 | 197664 | 2002 | -3017951 | 3380227 | 716761 | 165617 | 5005367 | 304220 | 64.3% | 13332 | 313 / 360 |
| ccgt_2005 | 2xccgt | 1690593 | 10004749 | 178140 | 2007 | 2704823 | 3639226 | 771681 | 178290 | 0 | -181961 | 100.0% | 8829 | 211 / 240 |
| ccgt_2020 | 2xccgt | 1690593 | -2437831 | -947831 | never | -755653 | 3852205 | 1536139 | 1147133 | 1492599 | 200678 | 87.3% | 9905 | 262 / 305 |
| coal_2000_15y | 1xcoal | 1253625 | 12275151 | 182145 | 2003 | 1439710 | 5803334 | 1221138 | 678455 | 1689091 | 522300 | 90.2% | 15817 | 386 / 260 |
| coal_2005 | 1xcoal | 1253625 | -1392676 | -102676 | never | -184991 | 1846500 | 543105 | 183177 | 999845 | 166185 | 83.1% | 5101 | 118 / 165 |
| coal_2020 | 1xcoal | 1253625 | -10480157 | -8630157 | never | -2307215 | 1932180 | 1021740 | 1157803 | 1629389 | 173897 | 76.0% | 5539 | 144 / 80 |
| neglect_1950 | 1xcoal | 1466435 | -2775049 | -1195049 | never | -686400 | 737873 | 200399 | 0 | 1060630 | 77555 | 65.0% | 4765 | 63 / 30 |
| neglect_2000 | 2xccgt | 1663687 | 542778 | 201541 | 2001 | -462209 | 1890476 | 520526 | 42634 | 1512968 | 170143 | 76.9% | 6114 | 156 / 80 |
| nuclear_1975 |  (FAIL) | 0 | -65100 | 74900 | never | -3100 | 0 | 0 | 0 | 0 | 0 | 100.0% | 0 | 0 / 0 |
| passive_1950 | 1xcoal | 1244250 | -46231 | 129499 | 1955 | -151789 | 717769 | 194650 | 0 | 549540 | 64599 | 77.7% | 3918 | 51 / 30 |
| passive_2000 | 2xccgt | 1690593 | 3667628 | 197664 | 2001 | -328008 | 1878804 | 517312 | 42375 | 1370848 | 169092 | 78.5% | 6152 | 149 / 80 |
| wind_1990 | 1xccgt +2w | 1425000 | 3172475 | 142368 | 1993 | 716138 | 816910 | 84392 | 0 | 0 | -40846 | 100.0% | 1973 | 49 / 80 |

What changed:
- **1950 and 1975 coal**: before, towns grew about 19 % a year (x5.5 in 10 years); the player
  had to keep buying plants, mostly oil and gas peakers (fuel 35-43 % of sales), and both 1950
  runs still had negative net cash after 10 years (-£0.5M and -£1.1M; operating profit positive,
  but all of it reinvested), one with lowest money £20k. After: net cash £0.8-2.0M after 10 years, payback in 7-9 years
  (1957-1959, 1982-1983), 100 % reliability, no negative money.
- **2000 gas**: profitable in both versions (cheap gas around 2000, payback 2 years). Before,
  one grid outgrew its 200 MW trunk line (peak 261 MW, 72 % reliability); after, both stay
  at 100 %.
- **2020**: before, the first grid (80 MW CCGT, wind and solar) could not be completed in one
  seed (the wind and solar builds were refused once the 80 MW CCGT, £1.5M at Low, had used most
  of the money: "no site for the renewables", no town connected) and went bankrupt in the other
  (2022 gas price spike, thin margin at a £120 tariff).
  After: both seeds solvent and reliable, operating profit £0.3-0.6M a year from 2025; net cash
  back to 0 in 2028 or just short of it after 10 years (payback about 9-10 years, the slowest
  era: gas plus carbon is about 65 % of the tariff in the 2020s).
- **Neglect**: a grid that supplies towns for 130 % of its capacity and never invests loses
  money every year in penalties and regulator fines (1950: -£2.8M net cash after 10 years
  against +£2.0M for `auto`; 2000: net cash £0.5M against £10.2M). A passive grid (85 %, no
  investment) drifts into blackouts as its towns grow (reliability 78 %, last year at a loss).
- **Coal after 2005**: a new coal grid in 2005 (`coal_2005`) ends with net cash -£1.4M and
  83 % reliability, the same start with CCGT (`ccgt_2005`) with +£10.0M. A coal grid started in
  2020 is bankrupt (carbon price 60 % of its fuel and carbon cost). An existing coal grid started
  in 2000 (`coal_2000_15y`, coal plus the gas turbines the player added as peakers) stays
  solvent through 2015 (net cash +£12.3M, operating profit in every year); its carbon price
  grows from £0.23M in 2005 to £0.68M in 2014 (12 % of sales), and the gas turbines move ahead
  of coal in the merit order. Its reliability falls to 90 % in the last year as the peak
  (386 MW) outgrows what the script builds (see the limitation below).
- **Batteries and nuclear** are not a first investment: `battery_2020` spends £1.8M first and
  the planner counted the 4-hour battery as 20 MW of firm capacity when it chose the towns; the
  first year already peaked at 73 MW against 60 MW (84 % reliability), the penalties used up the
  money, and nothing was left to follow the growth. (Before, the same run failed in the script:
  no substation site in a town.) a 150 MW nuclear plant (£16.9M at Low) does not fit
  the default loan in any era (`nuclear_1975` fails to build). Both are for grown companies.
  With a £30M maximum loan the same 1975 nuclear grid (`OPENGTD_EXTRA_CFG` with
  `max_loan = 30000000`, 5 years) builds, serves 99.9-100 % and has no frequency event with its
  default governor (56 MW/Hz, 0.2 s), although its daily load ramps run the swing simulation.

### With the game rules of decisions 71-77 (licence, tariff response, price cap, station price, import price, fines)

Rerun of the whole matrix (same player, 10 years; `tools/balance_matrix.sh`). The scripted
player builds its own plants on maps without industries, so the station purchase price and the
import price do not apply to it; it never changes the tariff. What changes is the failure state
and the fines:

- **Every `auto` run** (both seeds, 1950, 1975, 2000, 2020) is unchanged in substance: same
  plants, 100 % reliability, operating profit within 0.3 % of the table above, no licence strike
  and no negative money. Net cash differs by at most £0.2M (`auto_1950_31337` £0.81M against
  £1.01M). The eras stay playable.
- **Runs that fail now end the game** (the game pauses at the end of game chart, so their last
  year is the year of the revocation):
  - insolvent: `neglect_1950` (1953), `battery_2020` (2021), `coal_2020` (2023), `ccgt_2020`
    (2029);
  - unreliable (12 months below 80 % served): `passive_1950` (1959), `neglect_2000` (2007),
    `ccgt_2000_15y` (2013, the grid the script never reinforces, see the limitation below).
- **Not from this change**: the "After" table above was measured on an earlier `main`. Some
  comparison runs differ for reasons these rules cannot cause at tariff 100 on maps without
  industries (`coal_2005` now ends at 100 % reliability with +£1.3M net cash, was 83 % and
  -£1.4M; `coal_2020` and `ccgt_2020` lose less before their revocation): they come from the
  simulation changes merged into `main` since. Only the revocations and the regulator amounts
  below are attributed to decisions 71-77.
- **Fines**: the neglected grids pay much more to the regulator (`neglect_1950` £359k in its
  last year against £78k; `passive_2000` £733k against £169k; `coal_2000_15y` £2.26M against
  £0.52M), because every frequency event counts and the blackout fine grows with the minutes.

| Run | Plant at start | Spent | Net cash (money - loan) at end | Lowest money | Payback year | Operating profit last year | Sales last year | Fuel | Carbon | Penalties | Regulator | Reliability last year | Population | Peak / firm MW |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| auto_1950_31337 | 1xcoal | 1345406 | 809388 | 124582 | 1959 | 1420295 | 1999218 | 542160 | 0 | 0 | -99961 | 100.0% | 8466 | 116 / 140 |
| auto_1950_4242 | 1xcoal | 1244250 | 2018206 | 128972 | 1957 | 1462607 | 2032146 | 551090 | 0 | 0 | -101608 | 100.0% | 8816 | 117 / 140 |
| auto_1975_31337 | 1xcoal | 1170000 | 1480818 | 86193 | 1983 | 831268 | 1166726 | 317296 | 0 | 0 | -58336 | 100.0% | 3147 | 72 / 90 |
| auto_1975_4242 | 1xcoal | 1170000 | 804283 | 135906 | 1982 | 1626296 | 2252526 | 612639 | 0 | 0 | -112626 | 100.0% | 6465 | 154 / 175 |
| auto_2000_31337 | 2xccgt | 1545000 | 6292774 | 185077 | 2001 | 1534875 | 2180107 | 600273 | 49163 | 0 | -109006 | 100.0% | 5089 | 123 / 160 |
| auto_2000_4242 | 2xccgt | 1690593 | 10115252 | 197664 | 2002 | 2384697 | 3385321 | 932118 | 76457 | 0 | -169266 | 100.0% | 8955 | 219 / 280 |
| auto_2020_31337 | 1xccgt +2w +2s | 1254374 | 551066 | 96989 | 2028 | 406810 | 1132343 | 410801 | 306823 | 0 | -56617 | 100.0% | 2420 | 66 / 80 |
| auto_2020_4242 | 1xccgt +2w +2s | 1326280 | -76558 | 93307 | never | 548456 | 1659761 | 623680 | 465728 | 0 | -82988 | 100.0% | 3640 | 90 / 120 |
| battery_2020 | 1xccgt +2w +2s +1b | 1794374 | -1791578 | 108422 | never | 0 | 0 | 0 | 0 | 0 | 0 | 100.0% | 0 | 72 / 60 |
| ccgt_2000_15y | 2xccgt | 1690593 | 6595207 | 197664 | 2002 | -1205976 | 3654565 | 867457 | 123206 | 2553214 | 1119965 | 79.2% | 11872 | 297 / 360 |
| ccgt_2005 | 2xccgt | 1690593 | 9880795 | 178140 | 2007 | 2704824 | 3639226 | 771681 | 178290 | 0 | -181962 | 100.0% | 8829 | 211 / 240 |
| ccgt_2020 | 2xccgt | 1690593 | -1890212 | -260212 | never | 831858 | 3877573 | 1546256 | 1110200 | 233624 | -57825 | 97.8% | 9591 | 241 / 305 |
| coal_2000_15y | 1xcoal | 1253625 | 9211941 | 134177 | 2003 | -301290 | 5803334 | 1221138 | 678455 | 1689091 | 2263300 | 90.2% | 15817 | 386 / 260 |
| coal_2005 | 1xcoal | 1253625 | 1263348 | 155462 | 2012 | 2080768 | 3028502 | 562662 | 370291 | 0 | -151425 | 100.0% | 8045 | 194 / 230 |
| coal_2020 | 1xcoal | 1253625 | -2507989 | -587989 | never | -651335 | 1333496 | 1323587 | 624533 | 0 | -66675 | 100.0% | 3079 | 75 / 80 |
| neglect_1950 | 1xcoal | 1466435 | -2090318 | -510318 | never | -260002 | 692719 | 214708 | 0 | 301660 | 359373 | 86.0% | 4038 | 41 / 30 |
| neglect_2000 | 2xccgt | 1663687 | -1010897 | 201541 | 2002 | -1064598 | 1894794 | 471074 | 60098 | 1582749 | 738970 | 76.1% | 6289 | 152 / 80 |
| nuclear_1975 |  (FAIL) | 0 | -65100 | 74900 | never | -3100 | 0 | 0 | 0 | 0 | 0 | 100.0% | 0 | 0 / 0 |
| passive_1950 | 1xcoal | 1244250 | -1237368 | 112632 | never | -264770 | 708501 | 195448 | 0 | 440923 | 276316 | 81.1% | 3851 | 48 / 30 |
| passive_2000 | 2xccgt | 1690593 | 477050 | 197664 | 2001 | -891650 | 1878804 | 517312 | 42375 | 1370848 | 732734 | 78.5% | 6152 | 149 / 80 |
| wind_1990 | 1xccgt +2w | 1425000 | 3172475 | 142368 | 1993 | 716138 | 816910 | 84392 | 0 | 0 | -40846 | 100.0% | 1973 | 49 / 80 |

Limitation of the scripted player: it never reinforces lines. Once the peak of one substation
passes about 240 MW, standard lines (200 MW) start to trip (`ccgt_2000_15y` and `ccgt_2020`
from 2029: 62 and 264 trips, reliability 64-87 %). A human player upgrades trunk lines to
heavy double circuits; those runs are not balance failures.

### Yearly logs of the `auto` runs (seed 4242, after)

"Profit" includes construction; the regulator is negative when it pays a bonus.

#### auto_1950_4242

| Year | Money | Loan | Sales | Fuel | Maintenance | Carbon | Regulator | Penalties | Interest | Construction | Profit | Reliability | Population | Peak / firm MW |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| 1950 | 128972 | 1650000 | 484393 | 155005 | 30364 | 0 | -24220 | 0 | 28200 | 1844512 | -1549768 | 100.0% | 2699 | 28 / 50 |
| 1951 | 133589 | 1330000 | 534142 | 167574 | 39171 | 0 | -26707 | 0 | 32466 | 0 | 321338 | 100.0% | 3020 | 31 / 50 |
| 1952 | 150119 | 920000 | 655875 | 202392 | 41606 | 0 | -32794 | 0 | 25917 | 0 | 418454 | 100.0% | 3686 | 38 / 50 |
| 1953 | 143516 | 430000 | 736469 | 224197 | 43218 | 0 | -27396 | 1491 | 17583 | 0 | 477076 | 99.9% | 4234 | 44 / 50 |
| 1954 | 163593 | 950000 | 926821 | 275550 | 61088 | 0 | -46341 | 0 | 25667 | 1125030 | -514473 | 100.0% | 5410 | 57 / 80 |
| 1955 | 180444 | 210000 | 1098843 | 319668 | 67340 | 0 | -54942 | 0 | 17767 | 0 | 748710 | 100.0% | 5925 | 63 / 80 |
| 1956 | 185158 | 460000 | 1260042 | 360263 | 71971 | 0 | -48923 | 2779 | 4616 | 1125015 | -255979 | 99.9% | 6388 | 73 / 110 |
| 1957 | 720781 | 0 | 1430089 | 401428 | 90840 | 0 | -55590 | 3336 | 8434 | 0 | 981341 | 99.9% | 7171 | 85 / 110 |
| 1958 | 544706 | 0 | 1783889 | 492125 | 103541 | 0 | -89195 | 0 | 0 | 1476015 | -198897 | 100.0% | 8329 | 106 / 140 |
| 1959 | 2021915 | 0 | 2032146 | 551090 | 119757 | 0 | -101607 | 0 | 0 | 0 | 1462606 | 100.0% | 8816 | 117 / 140 |

#### auto_1975_4242

| Year | Money | Loan | Sales | Fuel | Maintenance | Carbon | Regulator | Penalties | Interest | Construction | Profit | Reliability | Population | Peak / firm MW |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| 1975 | 136324 | 1430000 | 453476 | 138455 | 28602 | 0 | -22674 | 0 | 26650 | 1610294 | -1328151 | 100.0% | 1454 | 35 / 55 |
| 1976 | 150392 | 1040000 | 622929 | 192668 | 37264 | 0 | -31147 | 0 | 27950 | 0 | 395894 | 100.0% | 1855 | 40 / 55 |
| 1977 | 151650 | 580000 | 706785 | 222467 | 38942 | 0 | -35339 | 0 | 20033 | 0 | 460382 | 100.0% | 1876 | 42 / 55 |
| 1978 | 145814 | 1290000 | 761794 | 245253 | 41550 | 0 | -38090 | 0 | 12784 | 1225171 | -725174 | 100.0% | 2217 | 50 / 85 |
| 1979 | 175711 | 710000 | 934002 | 296203 | 61578 | 0 | -46700 | 0 | 24833 | 0 | 597788 | 100.0% | 2676 | 64 / 85 |
| 1980 | 184547 | 1090000 | 1135173 | 364056 | 67007 | 0 | -56758 | 0 | 14833 | 1132687 | -386952 | 100.0% | 3335 | 76 / 115 |
| 1981 | 197379 | 240000 | 1292593 | 398903 | 85624 | 0 | -64630 | 3 | 20384 | 0 | 852009 | 100.0% | 3641 | 85 / 115 |
| 1982 | 1054042 | 0 | 1558125 | 461900 | 90935 | 0 | -77906 | 0 | 4400 | 0 | 1078496 | 100.0% | 4329 | 98 / 115 |
| 1983 | 778657 | 0 | 1744129 | 496169 | 97467 | 0 | -87207 | 0 | 0 | 1539217 | -301817 | 100.0% | 5397 | 122 / 145 |
| 1984 | 804283 | 0 | 2252526 | 612639 | 125917 | 0 | -112626 | 0 | 0 | 1639342 | -13046 | 100.0% | 6465 | 154 / 175 |

#### auto_2000_4242

| Year | Money | Loan | Sales | Fuel | Maintenance | Carbon | Regulator | Penalties | Interest | Construction | Profit | Reliability | Population | Peak / firm MW |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| 2000 | 209802 | 1590000 | 1258917 | 164237 | 60987 | 0 | -62946 | 0 | 35650 | 2538190 | -1477501 | 100.0% | 3058 | 75 / 120 |
| 2001 | 208125 | 550000 | 1268950 | 190535 | 73687 | 0 | -63448 | 0 | 30066 | 0 | 1037810 | 100.0% | 3238 | 76 / 120 |
| 2002 | 818978 | 0 | 1432394 | 243284 | 76957 | 0 | -55614 | 5709 | 10084 | 0 | 1151674 | 99.9% | 3602 | 85 / 120 |
| 2003 | 2039161 | 0 | 1510592 | 286313 | 78520 | 0 | -58743 | 3170 | 0 | 0 | 1201032 | 99.9% | 4276 | 103 / 120 |
| 2004 | 2711329 | 0 | 1964998 | 411135 | 92609 | 0 | -98250 | 0 | 0 | 898530 | 660674 | 100.0% | 5118 | 139 / 160 |
| 2005 | 3561876 | 0 | 2478537 | 567392 | 115379 | 153484 | -123927 | 0 | 0 | 943650 | 822259 | 100.0% | 6284 | 156 / 200 |
| 2006 | 5445747 | 0 | 2629867 | 653823 | 130906 | 83130 | -103265 | 5382 | 0 | 0 | 1859591 | 99.9% | 7198 | 174 / 200 |
| 2007 | 6687875 | 0 | 3102411 | 832399 | 142857 | 51114 | -155121 | 0 | 0 | 996150 | 1234712 | 100.0% | 7613 | 190 / 240 |
| 2008 | 8884002 | 0 | 3174972 | 914390 | 156807 | 61878 | -158749 | 0 | 0 | 0 | 2200346 | 100.0% | 7428 | 184 / 240 |
| 2009 | 10246009 | 0 | 3385321 | 932118 | 161015 | 76457 | -169266 | 0 | 0 | 0 | 2384697 | 100.0% | 8955 | 219 / 280 |

#### auto_2020_4242

| Year | Money | Loan | Sales | Fuel | Maintenance | Carbon | Regulator | Penalties | Interest | Construction | Profit | Reliability | Population | Peak / firm MW |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| 2020 | 124151 | 1740000 | 632400 | 70063 | 41664 | 84310 | -31620 | 0 | 29850 | 2076445 | -1638612 | 100.0% | 1505 | 35 / 80 |
| 2021 | 100306 | 1540000 | 635715 | 274898 | 54412 | 104696 | -31786 | 0 | 34466 | 0 | 198729 | 100.0% | 1447 | 40 / 80 |
| 2022 | 93307 | 1540000 | 667765 | 507349 | 55073 | 124641 | -33388 | 0 | 30800 | 0 | -17010 | 100.0% | 1350 | 30 / 80 |
| 2023 | 113423 | 1490000 | 634460 | 384968 | 54261 | 122118 | -23421 | 1620 | 30717 | 0 | 63897 | 99.9% | 1493 | 38 / 80 |
| 2024 | 135502 | 1330000 | 706479 | 341623 | 55796 | 146778 | -35324 | 0 | 29533 | 0 | 167773 | 100.0% | 1975 | 49 / 80 |
| 2025 | 139251 | 1000000 | 878831 | 309321 | 59136 | 195482 | -43942 | 0 | 26050 | 0 | 332484 | 100.0% | 2014 | 52 / 80 |
| 2026 | 135821 | 670000 | 893318 | 314348 | 59389 | 207759 | -35817 | 1679 | 19450 | 0 | 326210 | 99.9% | 2249 | 59 / 80 |
| 2027 | 146626 | 290000 | 1093108 | 397011 | 63534 | 273756 | -42347 | 2324 | 12767 | 0 | 385763 | 99.9% | 2651 | 68 / 80 |
| 2028 | 151593 | 710000 | 1279089 | 469011 | 70895 | 337051 | -63955 | 0 | 8067 | 881265 | -423545 | 100.0% | 3413 | 92 / 120 |
| 2029 | 150919 | 160000 | 1659761 | 623680 | 89902 | 465728 | -82988 | 0 | 13283 | 0 | 549856 | 100.0% | 3640 | 90 / 120 |

## Cost per MWh by era

Computed from the tables (price table, plant table, fuel years, carbon price) in 2020s pounds
per MWh (divide by 40 for 1950 game pounds at Medium, by 53 at Low). Full costs annualise the
capex at the default 2 % interest over 25 years; coal at 70 % load, CCGT at 60 %; wind and
solar at the capacity factors measured in the runs (wind 20.5 %, solar 16 %). The standard
tariff is £150.

| Year | Coal fuel | Coal fuel + carbon | Coal full cost (70 % load) | CCGT fuel | CCGT fuel + carbon | CCGT full cost (60 % load) | Wind levelised | Solar levelised | Carbon price per t |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1950 | 48 | 48 | 73 | — | — | — | — | — | 0 |
| 1960 | 40 | 40 | 65 | — | — | — | — | — | 0 |
| 1975 | 46 | 46 | 70 | — | — | — | — | — | 0 |
| 1980 | 48 | 48 | 73 | — | — | — | 183 | — | 0 |
| 1990 | 32 | 32 | 56 | 26 | 26 | 42 | 103 | — | 0 |
| 2000 | 24 | 24 | 48 | 20 | 20 | 36 | 83 | 212 | 0 |
| 2005 | 42 | 71 | 95 | 34 | 46 | 62 | 77 | 161 | 30 |
| 2010 | 45 | 54 | 78 | 39 | 43 | 60 | 71 | 110 | 10 |
| 2015 | 23 | 43 | 68 | 30 | 38 | 54 | 67 | 48 | 21 |
| 2020 | 23 | 77 | 102 | 20 | 42 | 58 | 63 | 36 | 57 |
| 2022 | 83 | 163 | 188 | 133 | 165 | 182 | 63 | 34 | 84 |
| 2025 | 40 | 133 | 157 | 60 | 97 | 113 | 63 | 33 | 98 |
| 2030 | 40 | 154 | 179 | 60 | 105 | 122 | 63 | 33 | 120 |
| 2040 | 40 | 188 | 213 | 60 | 119 | 136 | 63 | 33 | 156 |

- **Coal against gas**: coal is the only choice until 1990 (CCGT unlocks in 1990) and pays well
  against a £150 tariff. From 1990 CCGT is cheaper to run and to build. From 2005 the carbon
  price is in the merit order: in 2020 coal's fuel and carbon (£77) are almost twice CCGT's
  (£42), in 2030 (£154) above the tariff. An existing coal plant still covers its running cost
  until the mid 2020s, so the carbon price makes coal unattractive without bankrupting a
  fleet overnight; a new one after about 2010 is a poor investment.
- **Renewables**: wind costs £183 in 1980 and £103 in 1990 (learning curve), far above coal
  or gas; it reaches the full cost of CCGT around 2020 (£63 against £58) and is clearly cheaper
  from the 2022 gas spike on (CCGT £113-136 from 2025). Solar is dear until 2010 (£110) and the
  cheapest source from about 2015 (£36-48). Both earn only the fuel and carbon they save once a
  firm plant covers the peak, so in the game they pay when gas and carbon are dear (2022 on).
- **2022**: gas at 400 % of its reference makes every fuel-burning plant cost more than the
  tariff for a year; a reasonable player rides it out with the reserve, or raises the tariff.
  Lowest money over every month of the `auto` runs: 1950 £73k and £100k, 2020 £64k and £93k.

## Why the econ test margin dropped after the demand-by-era merge

The econ playability test (`tests/headless/econ`, seed 4242) fell from a year-3 profit of about
£38.7k to £15.7k, and its 1951 sales from £178k to £128k, without penalties:
- The only industry its substations supply is a forest. The old model gave every connected
  industry a flat 4 MW; the demand-by-era model (decision 61) gives a forest 1 MW, growing with
  its power factor to about 1.3-1.9 MW. The lost 2.7 MW on average is about 24 GWh a year:
  £53k of sales and £21k of fuel at the default Low construction cost (tariff £2.25 then).
- The regulator (new in the same merge) pays a reliable grid a bonus of about £7k a year;
  `GridReferencePrice` 1.5 -> 3 only sets the size of that bonus and the carbon price (none
  before 2005), so it raised the profit slightly.
- The town curve from 1950 to 1955 is unchanged (unit test).
- The thin margin itself is the test design: it borrows the full £2M and spends £134k, so it
  pays £40k a year of interest on idle money (the 2M loan came with decision 59).

Both causes are intended; the test is unchanged (it checks a profit in year 3, which still holds).
