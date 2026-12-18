#!/bin/bash

cd "$(dirname "$(readlink -f "$0")")"       # work from this directory, wherever it is called from

submissionFile=myCondor.job
runLists=fileLists/inputDSTlists.txt        # one line per run, written by getFiles.sh

[ -r ${runLists} ] || { echo "${runLists} not found, run ./getFiles.sh first"; exit 1; }
mkdir -p log root

for runList in $(cat ${runLists})
do
  echo "Submitting ${runList}"
  # a run made with getFiles.sh --pair-type has "list1,list2" or "list1,list2,list3" on every line: two or three lists per job
  case $(head -n 1 "${runList}" 2>/dev/null | tr -cd ',' | wc -c | tr -d ' ') in
    0) queueVars="dstList" ;;
    1) queueVars="dstList,dstList2" ;;
    2) queueVars="dstList,dstList2,dstList3" ;;
    *) echo "ERROR: ${runList}: more than three comma-separated lists on a line"; exit 1 ;;
  esac
  sed -i -e "s|^Queue.*|Queue ${queueVars} from ${runList}|" ${submissionFile}
  condor_submit ${submissionFile}
done
