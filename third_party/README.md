# Third-party dependencies

Third-party libraries used by SuperCharm are placed here following the
Paddle-style repository layout. Vendored sources are excluded from SuperCharm
lint and formatting checks.

Insight7 is a required dependency. During development it can be supplied via
`SUPERCHARM_INSIGHT7_DIR` or `INSIGHT7_ROOT`; when vendored as
`third_party/Insight7` it is discovered automatically.
