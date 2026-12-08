# Results

Measured on 2026-12-08 with rmw_rustorb 54f738e (rustorb-dds f9bd70b) on
ROS 2 Jazzy: rmw_fastrtps_cpp 8.4.5 (Fast DDS 2.14.6),
rmw_cyclonedds_cpp 2.2.4 (Cyclone DDS 0.10.5), rclcpp 28.1.21.
Intel Core i7-8700K (6 cores, 12 threads), 16 GB, Ubuntu 26.04
(Linux 7.0), governor `performance`, Docker with `--network host --ipc
host`. One run of 15 s for each row, so differences of a few percent
mean nothing. The CPU columns are percent of all 12 threads.

## In short

Latency at 1000 messages a second, mean in microseconds, messages
copied (BEST_EFFORT / RELIABLE):

| message | rmw_rustorb | rmw_fastrtps_cpp | rmw_cyclonedds_cpp |
|---|---|---|---|
| Array1k | 110 / 114 | 99 / 121 | 96 / 102 |
| Array64k | 112 / 116 | 141 / 130 | 115 / 107 |
| Array1m | 335 / 319 | 255 (70% lost) / 7045 | 606 / 830 |

Messages received in a second at the unlimited rate, messages copied
(BEST_EFFORT / RELIABLE):

| message | rmw_rustorb | rmw_fastrtps_cpp | rmw_cyclonedds_cpp |
|---|---|---|---|
| Array1k | 150799 / 124312 | 93638 / 91390 | 196862 / 172621 |
| Array64k | 75250 / 68288 | 71668 / 43744 | 31403 / 30804 |
| Array1m | 7250 / 6992 | 6152 / 3077 | 2095 / 1358 |

With loaned messages rmw_rustorb takes 209 / 219 microseconds for
Array1m at 1000 messages a second, with 0.2 to 0.4 percent of the CPU
on the publisher. At the unlimited rate a loan lets the publisher send
far more than the subscriber takes (Array1m: 142388 sent, 8913
received), and rmw_fastrtps_cpp with `--zero-copy` receives next to
nothing, since its data sharing lets the publisher overwrite what the
subscriber has not read yet: read those rows as what happens when the
publisher is not held back, not as throughput.

## Every run

| msg | reliability | rate | rmw | loan | sent/s | received/s | lost/s | latency mean (us) | latency max (us) | sub CPU (%) | pub CPU (%) |
|---|---|---|---|---|---|---|---|---|---|---|---|
| Array1k | BEST_EFFORT | 1000 | rmw_cyclonedds_cpp | copy | 999 | 999 | 0.0 | 96 | 318 | 0.3 | 0.2 |
| Array1k | BEST_EFFORT | 1000 | rmw_fastrtps_cpp | copy | 999 | 999 | 0.0 | 99 | 237 | 0.3 | 0.1 |
| Array1k | BEST_EFFORT | 1000 | rmw_fastrtps_cpp | loan | 999 | 999 | 0.0 | 94 | 223 | 0.3 | 0.2 |
| Array1k | BEST_EFFORT | 1000 | rmw_rustorb | copy | 999 | 999 | 0.0 | 110 | 234 | 0.4 | 0.2 |
| Array1k | BEST_EFFORT | 1000 | rmw_rustorb | loan | 999 | 999 | 0.0 | 108 | 282 | 0.4 | 0.2 |
| Array1k | BEST_EFFORT | max | rmw_cyclonedds_cpp | copy | 197042 | 196862 | 165.4 | 13 | 352 | 11.9 | 7.6 |
| Array1k | BEST_EFFORT | max | rmw_fastrtps_cpp | copy | 326921 | 93638 | 233276.2 | 1477 | 1829 | 13.2 | 7.6 |
| Array1k | BEST_EFFORT | max | rmw_fastrtps_cpp | loan | 1017514 | 1082 | 1016444.2 | 12 | 99 | 12.6 | 7.6 |
| Array1k | BEST_EFFORT | max | rmw_rustorb | copy | 157332 | 150799 | 6532.2 | 28 | 234 | 14.2 | 7.6 |
| Array1k | BEST_EFFORT | max | rmw_rustorb | loan | 155907 | 151758 | 4142.1 | 27 | 241 | 13.6 | 7.6 |
| Array1k | RELIABLE | 1000 | rmw_cyclonedds_cpp | copy | 999 | 999 | 0.0 | 102 | 219 | 0.2 | 0.2 |
| Array1k | RELIABLE | 1000 | rmw_fastrtps_cpp | copy | 999 | 999 | 0.0 | 121 | 257 | 0.4 | 0.3 |
| Array1k | RELIABLE | 1000 | rmw_fastrtps_cpp | loan | 999 | 999 | 0.0 | 111 | 240 | 0.4 | 0.3 |
| Array1k | RELIABLE | 1000 | rmw_rustorb | copy | 999 | 999 | 0.0 | 114 | 248 | 0.5 | 0.3 |
| Array1k | RELIABLE | 1000 | rmw_rustorb | loan | 999 | 999 | 0.0 | 111 | 275 | 0.5 | 0.3 |
| Array1k | RELIABLE | max | rmw_cyclonedds_cpp | copy | 172672 | 172621 | 48.7 | 14 | 269 | 11.0 | 7.6 |
| Array1k | RELIABLE | max | rmw_fastrtps_cpp | copy | 227882 | 91390 | 136477.2 | 603 | 2690 | 12.7 | 11.0 |
| Array1k | RELIABLE | max | rmw_fastrtps_cpp | loan | 379618 | 1322 | 378142.2 | 53 | 266 | 10.6 | 13.1 |
| Array1k | RELIABLE | max | rmw_rustorb | copy | 130944 | 124312 | 6632.8 | 47 | 259 | 14.3 | 8.5 |
| Array1k | RELIABLE | max | rmw_rustorb | loan | 131132 | 120441 | 10689.3 | 49 | 1253 | 14.5 | 8.4 |
| Array64k | BEST_EFFORT | 1000 | rmw_cyclonedds_cpp | copy | 999 | 999 | 0.0 | 115 | 242 | 0.3 | 0.3 |
| Array64k | BEST_EFFORT | 1000 | rmw_fastrtps_cpp | copy | 999 | 999 | 0.0 | 141 | 277 | 0.4 | 0.4 |
| Array64k | BEST_EFFORT | 1000 | rmw_fastrtps_cpp | loan | 999 | 999 | 0.0 | 98 | 220 | 0.3 | 0.1 |
| Array64k | BEST_EFFORT | 1000 | rmw_rustorb | copy | 999 | 999 | 0.0 | 112 | 251 | 0.4 | 0.2 |
| Array64k | BEST_EFFORT | 1000 | rmw_rustorb | loan | 999 | 999 | 0.0 | 115 | 228 | 0.4 | 0.2 |
| Array64k | BEST_EFFORT | max | rmw_cyclonedds_cpp | copy | 31403 | 31403 | 0.0 | 47 | 256 | 7.6 | 7.6 |
| Array64k | BEST_EFFORT | max | rmw_fastrtps_cpp | copy | 74743 | 71668 | 3066.2 | 216 | 437 | 11.9 | 7.6 |
| Array64k | BEST_EFFORT | max | rmw_fastrtps_cpp | loan | 1028804 | 743 | 1028263.0 | 13 | 205 | 12.8 | 7.6 |
| Array64k | BEST_EFFORT | max | rmw_rustorb | copy | 75250 | 75250 | 0.2 | 34 | 210 | 11.6 | 7.6 |
| Array64k | BEST_EFFORT | max | rmw_rustorb | loan | 152037 | 108054 | 43982.8 | 115 | 348 | 13.9 | 7.7 |
| Array64k | RELIABLE | 1000 | rmw_cyclonedds_cpp | copy | 999 | 999 | 0.0 | 107 | 240 | 0.4 | 0.4 |
| Array64k | RELIABLE | 1000 | rmw_fastrtps_cpp | copy | 999 | 999 | 0.0 | 130 | 357 | 0.5 | 0.5 |
| Array64k | RELIABLE | 1000 | rmw_fastrtps_cpp | loan | 999 | 999 | 0.0 | 107 | 327 | 0.4 | 0.3 |
| Array64k | RELIABLE | 1000 | rmw_rustorb | copy | 999 | 999 | 0.0 | 116 | 249 | 0.5 | 0.3 |
| Array64k | RELIABLE | 1000 | rmw_rustorb | loan | 999 | 999 | 0.0 | 115 | 227 | 0.5 | 0.2 |
| Array64k | RELIABLE | max | rmw_cyclonedds_cpp | copy | 30805 | 30804 | 0.0 | 48 | 298 | 7.8 | 7.6 |
| Array64k | RELIABLE | max | rmw_fastrtps_cpp | copy | 63454 | 43744 | 19702.1 | 232 | 565 | 11.0 | 8.8 |
| Array64k | RELIABLE | max | rmw_fastrtps_cpp | loan | 368514 | 237 | 368666.8 | 67 | 263 | 10.7 | 13.0 |
| Array64k | RELIABLE | max | rmw_rustorb | copy | 68331 | 68288 | 36.3 | 34 | 324 | 11.5 | 8.0 |
| Array64k | RELIABLE | max | rmw_rustorb | loan | 123278 | 87596 | 35681.4 | 138 | 298 | 14.3 | 8.4 |
| Array1m | BEST_EFFORT | 1000 | rmw_cyclonedds_cpp | copy | 999 | 999 | 0.0 | 606 | 998 | 2.8 | 3.6 |
| Array1m | BEST_EFFORT | 1000 | rmw_fastrtps_cpp | copy | 999 | 304 | 694.5 | 255 | 477 | 0.7 | 1.2 |
| Array1m | BEST_EFFORT | 1000 | rmw_fastrtps_cpp | loan | 999 | 999 | 0.0 | 159 | 314 | 0.8 | 0.1 |
| Array1m | BEST_EFFORT | 1000 | rmw_rustorb | copy | 999 | 999 | 0.0 | 335 | 608 | 1.1 | 1.3 |
| Array1m | BEST_EFFORT | 1000 | rmw_rustorb | loan | 999 | 999 | 0.0 | 209 | 406 | 1.2 | 0.2 |
| Array1m | BEST_EFFORT | max | rmw_cyclonedds_cpp | copy | 2217 | 2095 | 120.8 | 828 | 1593 | 7.8 | 7.6 |
| Array1m | BEST_EFFORT | max | rmw_fastrtps_cpp | copy | 6810 | 6152 | 657.0 | 228 | 493 | 8.6 | 7.6 |
| Array1m | BEST_EFFORT | max | rmw_fastrtps_cpp | loan | 1037034 | 0 | 1070587.5 | nan | nan | 10.7 | 7.6 |
| Array1m | BEST_EFFORT | max | rmw_rustorb | copy | 7250 | 7250 | 0.0 | 259 | 625 | 7.3 | 7.7 |
| Array1m | BEST_EFFORT | max | rmw_rustorb | loan | 142388 | 8913 | 133475.6 | 209 | 722 | 13.7 | 7.7 |
| Array1m | RELIABLE | 1000 | rmw_cyclonedds_cpp | copy | 999 | 999 | 0.0 | 830 | 1561 | 4.2 | 4.2 |
| Array1m | RELIABLE | 1000 | rmw_fastrtps_cpp | copy | 999 | 995 | 3.0 | 7045 | 16277 | 1.6 | 1.9 |
| Array1m | RELIABLE | 1000 | rmw_fastrtps_cpp | loan | 999 | 999 | 0.0 | 169 | 314 | 0.9 | 0.2 |
| Array1m | RELIABLE | 1000 | rmw_rustorb | copy | 999 | 999 | 0.0 | 319 | 750 | 1.1 | 1.2 |
| Array1m | RELIABLE | 1000 | rmw_rustorb | loan | 999 | 999 | 0.0 | 219 | 400 | 1.2 | 0.4 |
| Array1m | RELIABLE | max | rmw_cyclonedds_cpp | copy | 1823 | 1358 | 463.0 | 6189 | 12668 | 8.0 | 9.3 |
| Array1m | RELIABLE | max | rmw_fastrtps_cpp | copy | 4983 | 3077 | 1904.8 | 3208 | 4493 | 7.3 | 7.8 |
| Array1m | RELIABLE | max | rmw_fastrtps_cpp | loan | 382451 | 2 | 322967.5 | 166 | 290 | 10.6 | 13.0 |
| Array1m | RELIABLE | max | rmw_rustorb | copy | 6995 | 6992 | 1.6 | 267 | 3801 | 7.0 | 7.8 |
| Array1m | RELIABLE | max | rmw_rustorb | loan | 114891 | 8892 | 105998.8 | 236 | 405 | 13.9 | 8.3 |
