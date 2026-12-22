#!/bin/bash
# W5c image B2 only (stage w5c-b2): image A2's kernel, amethyst-webkit-lc=15. build-w5c-a2.sh builds both.
exec env W5C_IMG=b2 bash ~/unixnu/verify-w5c/build-w5c.sh
