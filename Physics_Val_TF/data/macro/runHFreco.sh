#!/bin/bash
#   runHFreco.sh <inputList | file.root> [nEvents=0] [outDir=<data>/root/] [nSkip=0] [inputList2] [inputList3]
#
#   inputList  a sublist made by getFiles.sh (one DST per line)
#   nEvents    events to process in total over the whole list, 0 = all of them
#   outDir     top directory for the nTuples (one sub-directory per channel)
#   nSkip      events to skip at the start of the list
#   inputList2, inputList3
#              optional extra inputs: a list (or one DST) of another DST type, e.g. DST_TRKR_SEED (clusters for dE/dx)
#              and DST_CALOFITTING next to DST_TRKR_TRACKS. A tracking-like list has the same segments in the same order
#              as the first one; a DST_CALOFITTING list has the calo DSTs that cover them. getFiles.sh --pair-type makes them.

source /opt/sphenix/core/bin/sphenix_setup.sh -n new

export USER="$(id -u -n)"
export LOGNAME=${USER}
export HOME=/sphenix/u/${LOGNAME}

USE_LOCAL_INSTALL=true

# Use the local install (your KFParticle changes live there).
# Turn off with:  USE_LOCAL_INSTALL=false  in the environment.
if [[ "${USE_LOCAL_INSTALL:-true}" == true ]]; then
  export SPHENIX=${HOME}/sPHENIX
  export MYINSTALL=$SPHENIX/install
  if [[ -d "${MYINSTALL}" ]]; then
    export LD_LIBRARY_PATH=$MYINSTALL/lib:$LD_LIBRARY_PATH
    export ROOT_INCLUDE_PATH=$MYINSTALL/include:$ROOT_INCLUDE_PATH
    export PATH="$HOME/.local/bin:$PATH"
    source /opt/sphenix/core/bin/setup_local.sh $MYINSTALL
  else
    echo "WARNING: USE_LOCAL_INSTALL=true but ${MYINSTALL} does not exist; using the release libraries"
  fi
fi

# From here on a typo should stop the job, not run with an empty value.
set -u

# --- where the macro lives: not the current directory ------------------------
# condor passes MACRO_DIR; otherwise use the directory of this script.
if [[ -n "${MACRO_DIR:-}" ]]; then
  macroDir=${MACRO_DIR}
else
  macroDir=$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)
fi
[[ -f "${macroDir}/Fun4All_HF.C" ]] || { echo "ERROR: ${macroDir}/Fun4All_HF.C not found"; exit 2; }
dataDir=$(cd "${macroDir}/.." && pwd)

# --- arguments ---------------------------------------------------------------
if [[ $# -lt 1 ]]; then
  echo "usage: runHFreco.sh <inputList | file.root> [nEvents=0] [outDir] [nSkip=0] [inputList2] [inputList3]"
  exit 2
fi
inDst=$1
nEvents=${2:-0}
outDir=${3:-${dataDir}/root_test}
nSkip=${4:-0}
inDst2=${5:-}
inDst3=${6:-}

[[ "${nEvents}" =~ ^[0-9]+$ ]] || { echo "ERROR: nEvents '${nEvents}' is not a number"; exit 2; }
[[ "${nSkip}"   =~ ^[0-9]+$ ]] || { echo "ERROR: nSkip '${nSkip}' is not a number"; exit 2; }

# relative paths are relative to where the job was started, before we change directory
[[ "${inDst}" == /* ]] || inDst=${PWD}/${inDst}
if [[ "${inDst}" == *.list || "${inDst}" == *.txt ]]; then
  [[ -s "${inDst}" ]] || { echo "ERROR: input list ${inDst} is missing or empty"; exit 2; }
  nDst=$(grep -c . "${inDst}")
else
  nDst=1
fi

# optional extra inputs (other DST types). A tracking-like type has the same segments in the same order as the first
# input; a DST_CALOFITTING list holds the calo DSTs that cover them (a calo DST holds many tracking segments), so its
# length is not compared. $1 = which input (2 or 3), $2 = path; sets the global nDstK and the path variable inDstK
checkExtra() {
  local k=$1 path=$2 n=0
  if [[ -n "${path}" ]]; then
    [[ "${path}" == /* ]] || path=${PWD}/${path}
    if [[ "${path}" == *.list ]]; then
      [[ -s "${path}" ]] || { echo "ERROR: input ${k} list ${path} is missing or empty"; exit 2; }
      n=$(grep -c . "${path}")
      if [[ "${path}" != *DST_CALO* && "${n}" != "${nDst}" ]]; then
        echo "WARNING: input 1 has ${nDst} DST file(s) and input ${k} has ${n}; the macro will stop if they are not the same segments"
      fi
    elif [[ "${path}" == *.root ]]; then
      n=1
    else
      echo "ERROR: input ${k} must be a .list file or a .root DST (got ${path})"; exit 2
    fi
  fi
  printf -v "inDst${k}" '%s' "${path}"; printf -v "nDst${k}" '%s' "${n}"
}
[[ -z "${inDst3}" || -n "${inDst2}" ]] || { echo "ERROR: input 3 given without input 2"; exit 2; }
checkExtra 2 "${inDst2}"
checkExtra 3 "${inDst3}"

[[ "${outDir}" == /* ]] || outDir=${PWD}/${outDir}
mkdir -p "${outDir}" || { echo "ERROR: cannot create ${outDir}"; exit 2; }
outDir=$(cd "${outDir}" && pwd)/      # the macro appends channel names, so keep the trailing slash

echo "runHFreco.sh on $(hostname) at $(date)"
echo "  input   : ${inDst} (${nDst} DST file(s))"
if [[ -n "${inDst2}" ]]; then echo "  input 2 : ${inDst2} (${nDst2} DST file(s))"; fi
if [[ -n "${inDst3}" ]]; then echo "  input 3 : ${inDst3} (${nDst3} DST file(s))"; fi
echo "  events  : ${nEvents} (0 = all)   skip: ${nSkip}"
echo "  output  : ${outDir}"
echo "  macro   : ${macroDir}/Fun4All_HF.C"

cd "${macroDir}" || exit 2

rootLog=$(mktemp "${_CONDOR_SCRATCH_DIR:-${TMPDIR:-/tmp}}/runHFreco.XXXXXX.log")
trap 'rm -f "${rootLog}"' EXIT

set -o pipefail
root.exe -q -b "Fun4All_HF.C(${nEvents},\"${inDst}\",\"${outDir}\",${nSkip},false,\"${inDst2}\",\"${inDst3}\")" 2>&1 | tee "${rootLog}"
rc=${PIPESTATUS[0]}
set +o pipefail

# The macro prints "Finished" as its last line. root.exe can return 0 after a failed load, so look for it.
if [[ ${rc} -eq 0 ]] && ! grep -q '^Finished' "${rootLog}"; then
  echo "ERROR: root exited 0 but Fun4All_HF.C never printed 'Finished' (macro failed to load or crashed)"
  rc=1
fi

echo "runHFreco.sh exit code ${rc} at $(date)"
exit ${rc}
