#!/usr/bin/env bash
# Read-back test for the LOQ 15ARP9 (83JC), BIOS PQCN26WW.
set -euo pipefail
shopt -s nullglob

fail() { printf '%s\n' "$*" >&2; exit 1; }
read_value() { cat -- "$1"; }
write_value() { printf '%s\n' "$2" > "$1"; }

platform=/sys/devices/platform/legion
[[ $(read_value /sys/class/dmi/id/product_name) == 83JC &&
   $(read_value /sys/class/dmi/id/bios_version) == PQCN26WW ]] ||
    fail "This test requires a Lenovo LOQ 83JC with BIOS PQCN26WW."
(( EUID == 0 )) || fail "Run this test as administrator from a local terminal."

devices=("$platform"/hwmon/hwmon*)
(( ${#devices[@]} == 1 )) || fail "Expected exactly one Legion hwmon device."
hwmon=${devices[0]}
mode_file=$platform/powermode
original_mode=$(read_value "$mode_file")
case "$original_mode" in
    1|2|3|255) ;;
    *) fail "Unrecognized power mode $original_mode." ;;
esac
[[ -w $mode_file ]] || fail "Power mode is not writable."

check_conditions() {
    local supply sensor temperature ac=0
    for supply in /sys/class/power_supply/*; do
        if [[ -r $supply/type && $(read_value "$supply/type") == Mains &&
              -r $supply/online && $(read_value "$supply/online") == 1 ]]; then
            ac=1
        fi
    done
    (( ac )) || fail "Connect AC power before testing."
    [[ $(read_value "$platform/fan_fullspeed") == 0 &&
       $(read_value "$platform/lockfancontroller") == 0 ]] ||
        fail "Turn off fan overrides before testing."
    for sensor in temp1_input temp2_input; do
        temperature=$(read_value "$hwmon/$sensor")
        [[ $temperature =~ ^[0-9]+$ ]] && (( temperature < 65000 )) ||
            fail "Both CPU and GPU readings must be below 65°C for this temporary test."
    done
}

curve_snapshot() {
    local file value
    for file in "$hwmon"/auto_points_size "$hwmon"/pwm*_auto_point*; do
        value=$(read_value "$file") || return 1
        printf '%s=%s\n' "${file##*/}" "$value" || return 1
    done
}

pending_file=
pending_original=
restore_mode=0
check_conditions
original_curve=$(curve_snapshot)
cleanup() {
    local status=$?
    trap - EXIT
    trap '' INT TERM HUP
    set +e
    if [[ -n $pending_file ]]; then
        if [[ $(read_value "$mode_file") != 255 ]] ||
           ! write_value "$pending_file" "$pending_original" ||
           [[ $(read_value "$pending_file") != "$pending_original" ]]; then
            printf 'RESTORE FAILED: %s should be %s°C in Custom mode.\n' \
                "$pending_file" "$pending_original" >&2
            status=1
        fi
    fi
    if (( restore_mode )); then
        if ! write_value "$mode_file" "$original_mode" ||
           [[ $(read_value "$mode_file") != "$original_mode" ]]; then
            printf 'RESTORE FAILED: original power mode was %s.\n' "$original_mode" >&2
            status=1
        fi
    fi
    if [[ $(curve_snapshot) == "$original_curve" &&
          $(read_value "$mode_file") == "$original_mode" ]]; then
        printf 'Original active power mode and fan table verified.\n'
    else
        printf 'RESTORE CHECK FAILED: active power mode or fan table differs from baseline.\n' >&2
        status=1
    fi
    exit "$status"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
trap 'exit 129' HUP

printf 'Model 83JC, BIOS PQCN26WW. Original power mode: %s.\n' "$original_mode"
if [[ $original_mode != 255 ]]; then
    restore_mode=1
    write_value "$mode_file" 255
fi
[[ $(read_value "$mode_file") == 255 ]] || fail "Custom mode did not activate."
[[ $(read_value "$hwmon/auto_points_size") == 10 ]] ||
    fail "Expected ten Custom curve steps."
custom_curve=$(curve_snapshot)

test_threshold() {
    local point=$1 requested=$2 actual accepted=0
    check_conditions
    [[ $(read_value "$mode_file") == 255 ]] || fail "Custom mode changed during the test."
    pending_file=$hwmon/pwm1_auto_point${point}_temp
    [[ -w $pending_file ]] || fail "CPU threshold for step $point is not writable."
    pending_original=$(read_value "$pending_file")
    [[ $pending_original =~ ^[0-9]+$ ]] && (( pending_original <= 127 )) ||
        fail "Unexpected original CPU threshold at step $point."
    if write_value "$pending_file" "$requested"; then
        actual=$(read_value "$pending_file")
        printf 'Custom CPU step %s: original %s°C, requested %s°C, read back %s°C.\n' \
            "$point" "$pending_original" "$requested" "$actual"
        [[ $actual == "$requested" ]] && accepted=1
    else
        printf 'Custom CPU step %s: the write of %s°C failed.\n' "$point" "$requested" >&2
    fi
    [[ $(read_value "$mode_file") == 255 ]] || fail "Custom mode changed during the test."
    write_value "$pending_file" "$pending_original"
    [[ $(read_value "$pending_file") == "$pending_original" ]] ||
        fail "Could not restore the original Custom threshold."
    pending_file=
    [[ $(curve_snapshot) == "$custom_curve" ]] || fail "The Custom table differs from baseline."
    if (( ! accepted )); then
        result=1
    fi
}

result=0
test_threshold 1 0
test_threshold 10 127
exit "$result"
