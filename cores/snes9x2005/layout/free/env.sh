# SPDX-License-Identifier: MIT
# layout/free/env.sh: sourced (bash) by the scripts here.  FREE: the programs, states and jobs table (default build/ext/snes-free);
# RT: work directory of the training (default $OUT/snes/free).
FD=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
_o=$(HERE=$(cd "$FD/../.." && pwd); unset TC; . "$HERE/../common.sh" > /dev/null; echo "$OUT $FROG2000")
export FREE=${FREE:-${_o#* }/build/ext/snes-free} RT=${RT:-${_o% *}/snes/free}; export JOBS_TSV=${JOBS_TSV:-$FREE/jobs.tsv}
. "$FD/../retrain/env.sh"
