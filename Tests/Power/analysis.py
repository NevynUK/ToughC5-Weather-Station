#
#   analysis.py -- analyse a weather station current capture: wakes, sleep current, average
#   current and battery life.  Used by capture.py and analyse.py.
#
import json
import os

import numpy as np

#
#   The board counts as awake while the current is above the wake threshold.  By default it is
#   chosen from the capture, a quarter of the way on a log scale from the sleep level (the
#   median, since the board sleeps most of the time) to the awake level (the 99.9th
#   percentile): close enough to the sleep level to catch the start of the boot, far enough to
#   ignore sleep noise.  If the two are less than WAKE_MIN_RATIO apart there are no clear wakes
#   and FALLBACK_THRESHOLD_A is used.
#
WAKE_MIN_RATIO = 2.0
WAKE_LOG_FRACTION = 0.25
FALLBACK_THRESHOLD_A = 2e-3
#
#   Gaps below the threshold shorter than this are part of the same wake (for example the
#   current dipping while the CPU waits).
#
WAKE_MERGE_S = 0.2
#
#   Wakes shorter than this are ignored as glitches (for example a current range switch).
#
WAKE_MIN_S = 0.005
#
#   Sleep current is measured away from the wakes by this margin, so the rails settling after
#   a wake do not count.
#
SLEEP_MARGIN_S = 1.0
BATTERY_MAH = 3000.0


def _segments(mask):
    """Return (start, stop) index pairs of the runs of True in mask."""
    edges = np.diff(mask.astype(np.int8), prepend=0, append=0)
    starts = np.flatnonzero(edges == 1)
    stops = np.flatnonzero(edges == -1)
    return list(zip(starts, stops))


def auto_threshold(current):
    """Pick a wake threshold from the capture (see WAKE_MIN_RATIO)."""
    finite = current[np.isfinite(current)]
    if len(finite) == 0:
        return FALLBACK_THRESHOLD_A
    sleep_level = max(float(np.median(finite)), 1e-7)
    awake_level = float(np.percentile(finite, 99.9))
    if awake_level < WAKE_MIN_RATIO * sleep_level:
        return FALLBACK_THRESHOLD_A
    return float(sleep_level * (awake_level / sleep_level) ** WAKE_LOG_FRACTION)


def analyse(current, voltage, fs, wake_threshold=None, battery_mah=BATTERY_MAH):
    """Analyse a capture.  Missing samples (NaN) are left out of the sums."""
    n = len(current)
    if wake_threshold is None:
        wake_threshold = auto_threshold(current)
    valid = np.isfinite(current) & np.isfinite(voltage)
    i = np.where(valid, current, 0.0).astype(np.float64)
    v = np.where(valid, voltage, 0.0).astype(np.float64)
    p = i * v
    valid_count = int(valid.sum())

    result = {
        'samples': n,
        'sampling_frequency': fs,
        'duration_s': n / fs,
        'missing_samples': n - valid_count,
        'wake_threshold_a': wake_threshold,
        'mean_current_a': float(i.sum() / valid_count) if valid_count else float('nan'),
        'mean_voltage_v': float(v.sum() / valid_count) if valid_count else float('nan'),
        'charge_c': float(i.sum() / fs),
        'energy_j': float(p.sum() / fs),
    }

    #
    #   Wakes: runs above the threshold, with short gaps merged and glitches dropped.  A wake
    #   cut by the start or the end of the capture is reported but marked incomplete.
    #
    merged = []
    for start, stop in _segments(valid & (current > wake_threshold)):
        if merged and (start - merged[-1][1]) < WAKE_MERGE_S * fs:
            merged[-1][1] = stop
        else:
            merged.append([start, stop])
    wakes = []
    for start, stop in merged:
        if (stop - start) < WAKE_MIN_S * fs:
            continue
        seg = slice(start, stop)
        wakes.append({
            'start_s': start / fs,
            'duration_s': (stop - start) / fs,
            'charge_mc': float(i[seg].sum() / fs * 1e3),
            'energy_mj': float(p[seg].sum() / fs * 1e3),
            'mean_current_ma': float(i[seg].mean() * 1e3),
            'peak_current_ma': float(np.nanmax(current[seg]) * 1e3),
            'complete': bool(start > 0 and stop < n),
        })
    result['wakes'] = wakes

    #
    #   Sleep: everything at least SLEEP_MARGIN_S away from any wake.
    #
    near_wake = np.zeros(n, dtype=bool)
    margin = int(SLEEP_MARGIN_S * fs)
    for wake in wakes:
        start = int(wake['start_s'] * fs)
        stop = start + int(wake['duration_s'] * fs)
        near_wake[max(0, start - margin):min(n, stop + margin)] = True
    sleeping = valid & ~near_wake
    if sleeping.any():
        result['sleep'] = {
            'duration_s': float(sleeping.sum() / fs),
            'mean_current_ua': float(i[sleeping].mean() * 1e6),
            'median_current_ua': float(np.median(i[sleeping]) * 1e6),
            'p01_current_ua': float(np.percentile(i[sleeping], 1) * 1e6),
            'p99_current_ua': float(np.percentile(i[sleeping], 99) * 1e6),
            'mean_power_uw': float(p[sleeping].mean() * 1e6),
        }

    #
    #   One cycle is wake start to the next wake start.  The average current over the complete
    #   cycles gives the battery life.
    #
    complete = [w for w in wakes if w['complete']]
    if len(complete) >= 2:
        first = int(complete[0]['start_s'] * fs)
        last = int(complete[-1]['start_s'] * fs)
        cycles = len(complete) - 1
        span = slice(first, last)
        mean_a = float(i[span].sum() / max(1, valid[span].sum()))
        periods = np.diff([w['start_s'] for w in complete])
        result['cycles'] = {
            'count': cycles,
            'mean_period_s': float(periods.mean()),
            'min_period_s': float(periods.min()),
            'max_period_s': float(periods.max()),
            'mean_current_ua': mean_a * 1e6,
            'charge_per_cycle_mc': float(i[span].sum() / fs / cycles * 1e3),
            'energy_per_cycle_mj': float(p[span].sum() / fs / cycles * 1e3),
            'battery_mah': battery_mah,
            'battery_life_days': (battery_mah / (mean_a * 1e3)) / 24.0 if mean_a > 0 else float('inf'),
        }
    return result


def report(result, device=None, uart_lines=None):
    """Format the result as text."""
    lines = []
    if device:
        lines.append(f'Device: {device}')
    lines.append(f'Captured {result["duration_s"]:.1f} s at {result["sampling_frequency"]} Hz '
                 f'({result["missing_samples"]} missing samples)')
    if uart_lines is not None:
        lines.append(f'UART: {uart_lines} lines logged')
    lines.append(f'Supply: {result["mean_voltage_v"]:.3f} V mean')
    lines.append(f'Overall: mean {result["mean_current_a"] * 1e6:.1f} uA, charge {result["charge_c"] * 1e3:.2f} mC, '
                 f'energy {result["energy_j"] * 1e3:.2f} mJ')

    wakes = result['wakes']
    lines.append(f'Wakes above {result["wake_threshold_a"] * 1e3:g} mA: {len(wakes)}')
    if wakes:
        lines.append('    start s   length ms   mean mA   peak mA   charge mC   energy mJ')
        for w in wakes:
            note = '' if w['complete'] else '   (cut by the capture)'
            lines.append(f'  {w["start_s"]:9.3f}   {w["duration_s"] * 1e3:9.1f}   {w["mean_current_ma"]:7.2f}   '
                         f'{w["peak_current_ma"]:7.1f}   {w["charge_mc"]:9.3f}   {w["energy_mj"]:9.2f}{note}')
        complete = [w for w in wakes if w['complete']]
        if complete:
            lines.append(f'  Complete wakes: mean length {np.mean([w["duration_s"] for w in complete]) * 1e3:.1f} ms, '
                         f'mean charge {np.mean([w["charge_mc"] for w in complete]):.3f} mC, '
                         f'mean energy {np.mean([w["energy_mj"] for w in complete]):.2f} mJ')

    sleep = result.get('sleep')
    if sleep:
        lines.append(f'Sleep ({sleep["duration_s"]:.1f} s, {SLEEP_MARGIN_S:g} s clear of wakes): mean {sleep["mean_current_ua"]:.1f} uA, '
                     f'median {sleep["median_current_ua"]:.1f} uA (1-99 %: {sleep["p01_current_ua"]:.1f} to {sleep["p99_current_ua"]:.1f} uA), '
                     f'{sleep["mean_power_uw"]:.1f} uW')
    else:
        lines.append('Sleep: no samples clear of the wakes')

    cycles = result.get('cycles')
    if cycles:
        lines.append(f'Cycles: {cycles["count"]}, period {cycles["mean_period_s"]:.2f} s '
                     f'({cycles["min_period_s"]:.2f} to {cycles["max_period_s"]:.2f}), '
                     f'{cycles["charge_per_cycle_mc"]:.3f} mC and {cycles["energy_per_cycle_mj"]:.2f} mJ per cycle')
        lines.append(f'Average current over complete cycles: {cycles["mean_current_ua"]:.1f} uA, '
                     f'so a {cycles["battery_mah"]:.0f} mAh cell lasts about {cycles["battery_life_days"]:.0f} days '
                     f'(no solar, no self-discharge)')
    else:
        lines.append('Cycles: fewer than two complete wakes, no average')
    return '\n'.join(lines)


def save(result, text, output):
    with open(os.path.join(output, 'summary.txt'), 'w', encoding='utf-8') as f:
        f.write(text + '\n')
    with open(os.path.join(output, 'summary.json'), 'w', encoding='utf-8') as f:
        json.dump(result, f, indent=2)


def plot(current, fs, result, output):
    """Save the whole trace (min/max per bin, log scale) and a close-up of one wake."""
    import matplotlib
    matplotlib.use('Agg')
    import matplotlib.pyplot as plt

    n = len(current)
    bins = min(n, 4000)
    per_bin = max(1, n // bins)
    usable = (n // per_bin) * per_bin
    reshaped = current[:usable].reshape(-1, per_bin)
    with np.errstate(all='ignore'):
        lo = np.nanmin(reshaped, axis=1)
        hi = np.nanmax(reshaped, axis=1)
        mean = np.nanmean(reshaped, axis=1)
    t = (np.arange(len(lo)) * per_bin + per_bin / 2) / fs
    floor = 1e-7
    fig, ax = plt.subplots(figsize=(14, 5))
    ax.fill_between(t, np.maximum(lo, floor) * 1e3, np.maximum(hi, floor) * 1e3, color='tab:blue', alpha=0.3, linewidth=0, label='min to max')
    ax.plot(t, np.maximum(mean, floor) * 1e3, color='tab:blue', linewidth=0.8, label='mean')
    ax.axhline(result['wake_threshold_a'] * 1e3, color='tab:red', linestyle='--', linewidth=0.8, label='wake threshold')
    ax.set_yscale('log')
    ax.set_xlabel('Time (s)')
    ax.set_ylabel('Current (mA)')
    ax.set_title('Supply current')
    ax.grid(True, which='both', alpha=0.3)
    ax.legend(loc='upper right')
    fig.tight_layout()
    fig.savefig(os.path.join(output, 'current.png'), dpi=120)
    plt.close(fig)

    complete = [w for w in result['wakes'] if w['complete']]
    if complete:
        wake = complete[0]
        start = max(0, int((wake['start_s'] - 0.2) * fs))
        stop = min(n, int((wake['start_s'] + wake['duration_s'] + 0.3) * fs))
        t = np.arange(start, stop) / fs
        fig, ax = plt.subplots(figsize=(14, 5))
        ax.plot(t, current[start:stop] * 1e3, linewidth=0.6)
        ax.set_xlabel('Time (s)')
        ax.set_ylabel('Current (mA)')
        ax.set_title(f'Wake at {wake["start_s"]:.2f} s: {wake["duration_s"] * 1e3:.0f} ms, '
                     f'{wake["charge_mc"]:.2f} mC, {wake["energy_mj"]:.1f} mJ')
        ax.grid(True, alpha=0.3)
        fig.tight_layout()
        fig.savefig(os.path.join(output, 'wake.png'), dpi=120)
        plt.close(fig)
