# Checks of the renewable island test (tests/headless/renew) on the GTD_HOUR log lines.
# Usage: awk -v solar=<farms> -f check.awk <log>. Prints PASS/FAIL lines; exit 1 on failure.
function abs(v) { return v < 0 ? -v : v }
function field(name,   i, n, kv) {
	for (i = 1; i <= NF; i++) { n = split($i, kv, "="); if (n == 2 && kv[1] == name) return kv[2] + 0 }
	return -1
}
function check(name, ok, detail) {
	if (ok) { print "PASS " name " (" detail ")" } else { print "FAIL " name " (" detail ")"; failed = 1 }
}
BEGIN {
	split("0 0 0 0 0 0 50 200 400 600 780 900 950 900 780 600 400 200 50 0 0 0 0 0", curve, " ")
	split("500 580 700 820 940 1000 1000 950 840 700 560 500", season, " ")
	n = 0; solar_bad = 0; wind_bad = 0; night_bad = 0; noon_bad = 0; storm_wind_bad = 0
}
/GTD_HOUR / {
	h = field("hour"); m = field("month"); d = field("date"); w = field("wind"); c = field("cloud"); sh = field("storm_h")
	sa = field("solar_avail"); wa = field("wind_avail"); bo = field("batt_out"); soc = field("soc"); tr = field("tripped"); sf = field("storm_faults")
	n++
	# Solar availability: capacity * clear sky curve * season * clouds.
	exp_s = solar * 5000 * curve[h + 1] / 1000 * season[m + 1] / 1000 * (1000 - int(c * 7 / 10)) / 1000
	if (abs(sa - exp_s) > 3 * solar) { solar_bad++; if (solar_bad < 4) print "  solar mismatch: " $0 " expected " exp_s }
	if ((h < 6 || h > 18) && sa != 0) night_bad++
	if (h == 12) { if (sa <= 0) noon_bad++; noon_sum[m] += sa; noon_n[m]++ }
	# Wind availability: cut-in 120, rated 700, storm cut-out 950.
	if (w < 120 || w >= 950) exp_w = 0; else if (w >= 700) exp_w = 6000; else { x = (w - 120) / 580; exp_w = 6000 * x * x * x }
	if (abs(wa - exp_w) > 3) { wind_bad++; if (wind_bad < 4) print "  wind mismatch: " $0 " expected " exp_w }
	if (w >= 950) wind_cutout++
	if (w >= 700 && w < 950) wind_rated++
	# Storm (storm_h is the number of storm hours left after this hour; a storm hour follows a line with storm_h > 0).
	if (prev_sh > 0) { storm_hours++; if (w < 900) storm_wind_bad++ }
	if (sh > 0 && tr > max_tripped) max_tripped = tr
	if (prev_sh > 0 && sh == 0 && storm_end == 0) storm_end = n
	if (storm_end > 0 && n == storm_end + 10) tripped_after = tr
	if (sh > 0 || (storm_end > 0 && n <= storm_end + 10)) last_faults = sf
	prev_sh = sh
	# Battery per day.
	if (!(d in seen)) { seen[d] = 1; days[++nd] = d }
	socd[d, h] = soc; hours[d]++
	if (h >= 17 && h <= 21 && bo > 0) evening[d] = 1
}
END {
	check("hours logged", n > 24 * 150, n " hours")
	check("solar follows clouds, season and time of day", solar_bad == 0, solar_bad " mismatches")
	check("no solar at night", night_bad == 0, night_bad " night hours with output")
	check("solar at noon", noon_bad == 0, noon_bad " noons without output")
	jan = noon_n[0] > 0 ? noon_sum[0] / noon_n[0] : 0; jun = noon_n[5] > 0 ? noon_sum[5] / noon_n[5] : 0
	check("summer noon above winter noon", noon_n[0] > 0 && noon_n[5] > 0 && jun > 1.5 * jan, "january " int(jan) " kW, june " int(jun) " kW")
	check("wind follows the power curve", wind_bad == 0, wind_bad " mismatches, " wind_rated " rated hours, " wind_cutout " cut-out hours")
	check("storm cut-out reached", wind_cutout > 0, wind_cutout " hours")
	check("storm winds", storm_hours > 0 && storm_wind_bad == 0, storm_hours " storm hours, " storm_wind_bad " below 900")
	check("storm faults lines", max_tripped > 0 && last_faults > 0, "max tripped " max_tripped ", faults " last_faults)
	check("faulted lines reclosed after the storm", storm_end > 0 && tripped_after == 0, "tripped 10 h after the storm: " tripped_after)
	full = 0; rise = 0; fall = 0; even = 0
	for (i = 1; i <= nd; i++) {
		d = days[i]; if (hours[d] != 24) continue
		full++
		if (socd[d, 15] > socd[d, 7]) rise++
		if (socd[d, 22] < socd[d, 16]) fall++
		if (d in evening) even++
	}
	check("battery charges midday", full > 0 && rise >= 0.8 * full, rise "/" full " days")
	check("battery discharges in the evening", full > 0 && fall >= 0.9 * full, fall "/" full " days")
	check("battery output in the evening peak", full > 0 && even >= 0.9 * full, even "/" full " days")
	exit failed
}
