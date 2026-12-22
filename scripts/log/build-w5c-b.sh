#!/bin/bash
# W5c image B only (stage w5c-b): image A's kernel, amethyst-webkit-lc=15. build-w5c.sh builds both.
exec env W5C_IMG=b bash ~/unixnu/verify-w5c/build-w5c.sh
