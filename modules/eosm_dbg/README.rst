EOS M standby mode test tools
=============================

EXPERIMENTAL, EOS M firmware 2.0.2 only. Not needed for shooting.

Test tools used to develop the eosm3x3 module: show Canon's movie mode
block and sensor registers, switch the sensor drive mode by hand, and
capture Canon's own debug messages.

Menu: Debug -> EOSM 1/3 standby test. Output: EOSM3X3.LOG, EOSM3REG.LOG
and EOSM3Dnn.BIN in the ML settings folder, plus Canon's log files.

Turn "EOSM native 3x3 standby" OFF before using Force and Restore.
Some items start an H.264 recording by themselves.

Written with an LLM (Claude) from ROM analysis and camera logs.

:Author: (experimental, LLM-assisted)
:License: GPL
:Summary: EOS M: test tools for the sensor drive mode in movie standby
