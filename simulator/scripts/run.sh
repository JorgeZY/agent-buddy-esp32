#!/usr/bin/env bash
set -euo pipefail
simulator_root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
simulator_build="${AGENT_SIM_BUILD_DIR:-$simulator_root/build}"
cmake -S "$simulator_root" -B "$simulator_build" -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build "$simulator_build" --parallel "${AGENT_SIM_JOBS:-4}"
exec "$simulator_build/agent-buddy-sim" "$@"
