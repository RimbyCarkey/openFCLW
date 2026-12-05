# G2 hardware checks before use on another pair

December 4, 2026 source audit of openFCLW and the published openCFW
[`v2.2.6.10` reference](https://github.com/kalanihelekunihi/evenRealities-openCFW/tree/6ef58ebfabe35e8bcdb8009bdf503324093dc353).
The previous [USB-case read](nor/README.md) physically qualified the two
brightness fields on one pair. The [follow-up receipt](../../../evidence/m23-g2-factory-display-and-imu-dec04.json)
records the bilateral factory values, the stationary right IMU check, and the
emulated panel ID gate. A second pair and a worn brightness comparison remain
open.

| Area | Gap in openFCLW | Smallest check |
| --- | --- | --- |
| Panel compatibility | The driver initializes JBD4010. The wire driver checks the two middle ID bytes before sending panel configuration. The reference also has an A6N-G path. | Qualify the read alignment and expected chip/status ID on both temples, then gate panel commands on a supported result. Test known, missing, and unexpected IDs offline. On unknown hardware, stop before sending panel configuration. No NOR record is needed for the chip ID. |
| Brightness and light sensor | The reader confirmed different per-eye ceilings on this pair. The reference and indoor curves use a default light multiplier of `78953` unless an explicit RAM calibration receipt is supplied. | The reader now includes the right temple's `nvSysDt.lux_base`. For matching an existing stock user setting, also read the separate `kvAlsScale` record. It belongs to the learned brightness profile. Verify both CRC levels and compare scaled lux and the selected brightness indoors and outdoors. |
| Optical alignment | JBD4010 setup defaults to X=12, Y=10. A calibrated RAM build can use the measured offsets. The published driver applies `nvSysDt.canvas_x/canvas_y` after its startup clear sweep. | The NOR report includes these bytes for each temple. Compare the actual outer markers and stereo alignment in RAM before accepting a different final offset. Keep the startup black and offset sweep in the comparison. |
| Head-up and IMU | The IMU driver already checks WHO_AM_I. Head-up uses the orientation qualified on this bench. The reference reads `nvSCaldAG` for accel/gyro offsets and its mounting matrix. | The right report validates the record CRC, finite values, and a basic mounting-matrix plausibility check. Qualify the coefficients before using them for motion or compass. Test intentional looks, shoulder tilt, return to level, and rearm on the wearer. |
| Touch, wear, and audio | Existing drivers consume data from the resident controllers. The touch controller has its own persistent baseline and hold threshold. | Preserve the controller images and settings. Check gestures and wear on both sides and run mono audio cadence and speech checks through the current host paths. Identify touch or GX8002 version through the existing interfaces when needed. A touch EEPROM read belongs in a future controller-replacement task. |
| Battery, case, and pairing | Battery percent is an estimate from loaded VBAT in the current driver. The main application owns its bond journal and uses case telemetry. | Use the existing case and PMIC readings for dock, charge complete, and undock. Use the reboot/reconnect check and compare bond journal checksums across upgrades. Use a measured charge/discharge reference if battery percentage accuracy becomes an acceptance criterion. |

Source pointers for the proposed checks include the [openCFW hardware findings](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/6ef58ebfabe35e8bcdb8009bdf503324093dc353/g2/docs/reference/findings-hardware-drivers.md),
[JBD4010 startup configuration](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/6ef58ebfabe35e8bcdb8009bdf503324093dc353/g2/src/apollo-main/drivers/display/display-uled/display_driver_uled_type0_configure.c),
and [sensor calibration records](https://github.com/kalanihelekunihi/evenRealities-openCFW/blob/6ef58ebfabe35e8bcdb8009bdf503324093dc353/g2/src/apollo-main/storage/nvdb/service_nvdb_sensor_caldata.c).
Existing openFCLW paths are [panel initialization](panel/panel-wire.c),
[brightness curves](stereo/ambient-reference-curve.h), [IMU](stereo/physical-imu.inc),
[battery](stereo/physical-battery.inc), and [application install and readback](stereo/install.py).

For another pair, confirm board and case support and positively identify both
panels first. Read and validate their own display calibration, followed by
a RAM-only full-panel pattern, synchronized brightness changes, and a
return to installed firmware. Verify the immutable app prefix, normal case
routing and stereo on the installed app. The application-only installer
already range-checks writes and verifies exact app readback. Its development
upgrade also checks the bond journal. Keep the case, peripheral firmware,
OTP, and factory NOR outside that application write path.

Export only the needed calibration fields or a pass/fail result. Leave serials,
BLE keys, and raw storage reads out of the shared report. Keep experimental
drive settings disabled on an unqualified board or panel, and treat missing
or invalid calibration as an explicit result in the preflight.
