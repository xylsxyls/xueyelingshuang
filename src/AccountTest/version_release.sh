#!/bin/sh
account_bit=${1:-64}
"$CLOUD_REBUILD" Account "$account_bit" lib release same || exit $?
"$CLOUD_REBUILD" PlatformTest "$account_bit" lib release same || exit $?