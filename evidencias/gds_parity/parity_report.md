# GDS-1202B Differential Parity Report (Native C++23 vs Official Firmware V1.32)

- **Generated (UTC):** `2026-12-15T19:01:04.030882+00:00`
- **Elapsed:** `226.06 s`
- **Reference:** Unmodified GDS-1202B V1.32 firmware in native Windows QEMU 10.0.0 (xilinx-zynq-gds1000b) + modeled PL FPGA
- **Physical Bench Unit Validation:** `PENDING`
- **Core checks only:** `passed=17`, `failed=0`
- **All measurement pairs:** 207/216 within tolerance; 0 outside, 1 one-sided, 8 unavailable on both sides.

## Binary SHA-256 Provenance

| Artifact | Size (bytes) | SHA-256 |
|---|---:|---|
| `lab_3d_exe` (`lab_3d.exe`) | `8017920` | `7096204760508f63e610c31ccd5abe649148681dac5658589e89552ba5324702` |
| `gds_bridge_daemon_exe` (`gds_bridge_daemon.exe`) | `158208` | `aae90646eafab4b943d19c12fb8229f48739c28158f1883d722bbc347c2a2729` |
| `qemu_system_arm_exe` (`qemu-system-arm.exe`) | `25499182` | `22dce12966e48955ff6ae5875baf8e8cb74dfd04ce2d449a81a2abb04c8ace2d` |
| `firmware_zip` (`GDS-1000B-v1.32-oficial.zip`) | `24690040` | `ed6f2e4abfd5746283b67ea350122fddfe54e60a075392990189253c9bfb97e2` |

## Checks

| Suite | Check | Status | Detail |
|---|---|---|---|
| `setup` | `bridge_connected` | `CONFIRMED` | connected=True port=59253 transport='win32-shm' tools=130 |
| `A_scpi` | `idn_parity` | `CONFIRMED` | native='GW,GDS-1202B,GDS1202B-NAT,V1.32' vs fw='GW,GDS-1202B,EMU000001,V1.32' |
| `A_scpi` | `lrn_142_keys_exact` | `CONFIRMED` | native_keys=142 fw_keys=142 missing=[] extra=[] |
| `A_scpi` | `lrn_default_values` | `CONFIRMED` | matched=141/141 diffs=[] |
| `A_scpi` | `scpi_roundtrips_20` | `CONFIRMED` | 22/22 matched; mismatches=[] |
| `A_scpi` | `ext_blocked_when_ch1_ch2_on` | `CONFIRMED` | native='CH1' fw='CH1' (both reject EXT with CH1+CH2 ON) |
| `B_panel` | `atlas_all_439_edges_100pct` | `CONFIRMED` | edges=439/439 (100.0%), nodes=83/83, inline_steps=32, divergences=[] |
| `B_panel` | `help_toggle_trap_v132` | `CONFIRMED` | Default_kept_help=True, Help_exited=True |
| `B_panel` | `atlas_roots_3d_dispatch` | `CONFIRMED` | 15/15 roots opened cleanly via 3D controls; issues=[] |
| `B_panel` | `ch2_real_visibility_lcdc_0x84` | `CONFIRMED` | both={'ch_disp_mask': 3, 'led': 67, 'ch1_yellow_px': 2849, 'ch2_cyan_px': 3392} / ch2_off(live_sig)={'ch_disp_mask': 1, 'led': 65, 'ch1_yellow_px': 3392, 'ch2_cyan_px': 0} / ch1_off(live_sig)={'ch_disp_mask': 2, 'led': 66, 'ch1_yellow_px': 0, 'ch2_cyan_px': 3392} |
| `B_panel` | `live_firmware_os_sendinput` | `CONFIRMED` | fw V/div:1.000E-01->2.000E-01->def:2.000E+00 / fw s/div:1.000000e-05->2.000000e-05 / fw CH2:ON |
| `B_panel` | `knob_push_to_zero_hpos` | `CONFIRMED` | native: -4.000E-07->0.000E+00 / fw: -5.000E-05->0.000E+00 |
| `B_panel` | `unsupported_1202b_popups` | `CONFIRMED` | 5/5 showed 'Not supported for this model!' popup |
| `C_random_walk` | `seed_1202_25_steps` | `CONFIRMED` | 25/25 matched; fails=[] |
| `D_el2110_presets` | `all_14_presets_scpi` | `CONFIRMED` | 14/14 EL-2110 presets valid 142-field SCPI; errs=[] |
| `E_measurements` | `all_36_queries_6_waveforms_native` | `CONFIRMED` | native_scpi_ok=216/216 (36 items x 6 waveforms) |
| `E_measurements` | `firmware_vs_native_numeric_agreement` | `CONFIRMED` | both_numeric=207, within_tol=207/207, one_sided=1, unavailable_both=8, all_pairs_verified=False, core_V_pass=True |

## Suite E — Sampled core measurements and all unverified pairs (36 items × 6 waveforms)

| Waveform | Item | Native C++23 | Firmware V1.32 | Agree |
|---|---|---|---|---|
| `sine_1khz_4vpp` | `PK2PK` | `4.062E+00` | `4.000E+00` | `True` |
| `sine_1khz_4vpp` | `MAX` | `2.031E+00` | `2.000E+00` | `True` |
| `sine_1khz_4vpp` | `MIN` | `-2.031E+00` | `-2.000E+00` | `True` |
| `sine_1khz_4vpp` | `MEAN` | `4.567E-05` | `2.800E-05` | `True` |
| `sine_1khz_4vpp` | `RMS` | `1.413E+00` | `1.410E+00` | `True` |
| `sine_1khz_4vpp` | `PERIOD` | `1.000E-03` | `1.002E-03` | `True` |
| `sine_1khz_4vpp` | `FREQ` | `9.998E+02` | `9.980E+02` | `True` |
| `sine_1khz_4vpp` | `PHASE` | `3.156E+00` | `2.400E+00` | `True` |
| `square_1khz_4vpp` | `PK2PK` | `4.062E+00` | `4.000E+00` | `True` |
| `square_1khz_4vpp` | `MAX` | `2.031E+00` | `2.000E+00` | `True` |
| `square_1khz_4vpp` | `MIN` | `-2.031E+00` | `-2.000E+00` | `True` |
| `square_1khz_4vpp` | `MEAN` | `-1.287E-03` | `-1.380E-03` | `True` |
| `square_1khz_4vpp` | `RMS` | `1.996E+00` | `1.980E+00` | `True` |
| `square_1khz_4vpp` | `PERIOD` | `1.001E-03` | `1.002E-03` | `True` |
| `square_1khz_4vpp` | `FREQ` | `9.993E+02` | `9.981E+02` | `True` |
| `square_1khz_4vpp` | `PHASE` | `2.335E+00` | `2.500E+00` | `True` |
| `triangle_500hz_3vpp` | `PK2PK` | `3.000E+00` | `2.960E+00` | `True` |
| `triangle_500hz_3vpp` | `MAX` | `1.500E+00` | `1.480E+00` | `True` |
| `triangle_500hz_3vpp` | `MIN` | `-1.500E+00` | `-1.480E+00` | `True` |
| `triangle_500hz_3vpp` | `MEAN` | `4.063E-04` | `4.000E-05` | `True` |
| `triangle_500hz_3vpp` | `RMS` | `8.664E-01` | `8.660E-01` | `True` |
| `triangle_500hz_3vpp` | `PERIOD` | `2.001E-03` | `2.004E-03` | `True` |
| `triangle_500hz_3vpp` | `FREQ` | `4.996E+02` | `4.990E+02` | `True` |
| `triangle_500hz_3vpp` | `PHASE` | `2.923E+00` | `1.800E+00` | `True` |
| `pulse_2khz_25pct` | `PK2PK` | `3.250E+00` | `3.200E+00` | `True` |
| `pulse_2khz_25pct` | `MAX` | `1.625E+00` | `1.600E+00` | `True` |
| `pulse_2khz_25pct` | `MIN` | `-1.625E+00` | `-1.600E+00` | `True` |
| `pulse_2khz_25pct` | `MEAN` | `-7.998E-01` | `-8.020E-01` | `True` |
| `pulse_2khz_25pct` | `RMS` | `1.593E+00` | `1.580E+00` | `True` |
| `pulse_2khz_25pct` | `PERIOD` | `4.996E-04` | `5.009E-04` | `True` |
| `pulse_2khz_25pct` | `FREQ` | `2.002E+03` | `1.996E+03` | `True` |
| `pulse_2khz_25pct` | `PHASE` | `5.010E+00` | `5.500E+00` | `True` |
| `lab8_rc_10khz_phase` | `PK2PK` | `4.000E+00` | `3.920E+00` | `True` |
| `lab8_rc_10khz_phase` | `MAX` | `2.000E+00` | `1.960E+00` | `True` |
| `lab8_rc_10khz_phase` | `MIN` | `-2.000E+00` | `-1.960E+00` | `True` |
| `lab8_rc_10khz_phase` | `MEAN` | `1.918E-04` | `-3.960E-04` | `True` |
| `lab8_rc_10khz_phase` | `RMS` | `1.394E+00` | `1.390E+00` | `True` |
| `lab8_rc_10khz_phase` | `PERIOD` | `1.000E-04` | `1.002E-04` | `True` |
| `lab8_rc_10khz_phase` | `FREQ` | `9.999E+03` | `9.980E+03` | `True` |
| `lab8_rc_10khz_phase` | `PHASE` | `3.262E+01` | `3.270E+01` | `True` |
| `lab10_bridge_rectifier` | `PK2PK` | `1.675E+01` | `1.680E+01` | `True` |
| `lab10_bridge_rectifier` | `MAX` | `8.375E+00` | `8.400E+00` | `True` |
| `lab10_bridge_rectifier` | `MIN` | `-8.375E+00` | `-8.400E+00` | `True` |
| `lab10_bridge_rectifier` | `MEAN` | `-6.757E-04` | `3.520E-03` | `True` |
| `lab10_bridge_rectifier` | `RMS` | `6.532E+00` | `6.550E+00` | `True` |
| `lab10_bridge_rectifier` | `PERIOD` | `1.666E-02` | `1.671E-02` | `True` |
| `lab10_bridge_rectifier` | `FREQ` | `6.001E+01` | `5.984E+01` | `True` |
| `lab10_bridge_rectifier` | `FRR` | `?` | `?` | `False` |
| `lab10_bridge_rectifier` | `FRF` | `?` | `?` | `False` |
| `lab10_bridge_rectifier` | `FFR` | `?` | `?` | `False` |
| `lab10_bridge_rectifier` | `FFF` | `?` | `?` | `False` |
| `lab10_bridge_rectifier` | `LRR` | `?` | `?` | `False` |
| `lab10_bridge_rectifier` | `LRF` | `?` | `?` | `False` |
| `lab10_bridge_rectifier` | `LFR` | `?` | `?` | `False` |
| `lab10_bridge_rectifier` | `LFF` | `?` | `?` | `False` |
| `lab10_bridge_rectifier` | `PHASE` | `?` | `-1.744E+02` | `False` |
