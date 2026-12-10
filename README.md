# ESP32-S3 `BLE assert lld_con.c 3397` reproduction

A minimal NimBLE peripheral that crashes the ESP32-S3 Bluetooth controller when an iPad connects:

```
BLE assert lld_con.c 3397, param 00000001 00000000
Guru Meditation Error: Core  0 panic'ed (Interrupt wdt timeout on CPU0).
```

Reported upstream as [espressif/esp-idf#15311](https://github.com/espressif/esp-idf/issues/15311).

## Reproduce

1. Flash an ESP32-S3 from the browser in one click with [ESP Web Toolkit](https://nebkat.github.io/esp-web-toolkit/#/oneclick?bundle=https%3A%2F%2Fraw.githubusercontent.com%2Fnebkat%2Fesp-idf-lld-con-3397%2Fbundle%2Flld-con-3397-esp32s3.zip) (Chrome or Edge), flash an image from the [latest release](https://github.com/nebkat/esp-idf-lld-con-3397/releases/latest), or build and flash it with ESP-IDF v6.1.1:
   ```
   idf.py set-target esp32s3
   idf.py flash monitor
   ```
2. On an iPad, open a BLE app such as LightBlue or nRF Connect and connect to `lld-con-3397`.
3. The iPad does not always overlap the two updates, so connect again if a connection survives.

Output from an ESP32-S3 with an iPad, which crashed on each of three connections in a row:

```
I (64375) repro: connect: status=0 handle=1
I (64375) NimBLE: GAP procedure initiated: 
I (64375) NimBLE: connection parameter update; conn_handle=1 itvl_min=12 itvl_max=12 latency=0 supervision_timeout=600 min_ce_len=0 max_ce_len=0
I (64385) repro: requested connection parameters: rc=0
BLE assert lld_con.c 3397, param 00000001 00000000
Guru Meditation Error: Core  0 panic'ed (Interrupt wdt timeout on CPU0). 
...
Backtrace: 0x40006fc8:0x3fca3210 0x4001c7d2:0x3fca3230 0x400139ef:0x3fca3250 0x4203589d:0x3fca3280 0x42035e11:0x3fca32a0 0x42035e3d:0x3fca32c0 0x420355a9:0x3fca32e0 0x40012e7d:0x3fca3360 0x42034147:0x3fca3380 0x4000d025:0x3fca33b0 0x4002c4a5:0x3fca33d0 0x420323df:0x3fca33f0 0x40379cbd:0x3fca3410 0x40379e9f:0x3fca3430 0x42045892:0x3fca3460
```

A Mac or an Android phone connecting to the same firmware does not trigger it: neither sends a PHY update while the connection update is pending.

## What happens

On connect the peripheral asks for new connection parameters, and its default PHY preference allows 2M. The iPad answers the request with an `LL_CONNECTION_UPDATE_IND` (instant 11) and then, at connection event 8, sends `LL_PHY_UPDATE_IND` for 2M (instant 15). The two instants don't overlap.

The controller's link layer (in ROM) keeps a single instant-based procedure per link: `r_lld_con_param_update`, `r_lld_con_ch_map_update` and `r_lld_con_phys_update` each assert when the slot is already taken, and the LLC layer passes the peer's PHY update down without checking. `param 00000001` is the pending connection update.

The ESP32-C3 ROM contains the identical check.

## Avoiding it

Turning off either option in `idf.py menuconfig` → *Reproduction* should avoid the crash:

- `REPRO_REQUEST_CONN_PARAMS`: don't request connection parameters on connect.
- `REPRO_PREFER_2M`: don't accept the 2M PHY, so the central's PHY update changes nothing.

Neither is a fix: any central that schedules a second instant-based procedure before the first one's instant still resets the chip.
