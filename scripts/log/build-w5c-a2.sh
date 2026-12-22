#!/bin/bash
# W5c images A2 + B2 (stages w5c-a2, w5c-b2; PLAN-wifi.md 51.11): the A2/B2 kernel, amethyst-webkit-lc=7 then 15.
exec env W5C_IMG=a2 bash ~/unixnu/verify-w5c/build-w5c.sh
