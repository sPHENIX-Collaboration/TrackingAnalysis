# Data macro for Physics Validation TF
This support starting from any level of DSTs, and produce various QA outputs

**To run on data: two steps.**

1. Edit the block at the top of ``getFiles.sh`` and run it
```
runs=(79516 79515)                    # run numbers
species=run3pp
buildTag=ana581_2026p005_v001         # FileCatalog tag
dstType=DST_TRKR_TRACKS               # any DST type
dstsPerJob=100
```
```
./getFiles.sh
```
2. Submit
```
./submitCondorJobs.sh
```
(``sh getFiles.sh`` / ``sh submitCondorJobs.sh`` work too.)

``getFiles.sh`` finds the DSTs of those runs in the FileCatalog, splits each run into lists of ``dstsPerJob`` DSTs and writes ``fileLists/inputDSTlists.txt`` (one line per run). ``submitCondorJobs.sh`` is a short loop: for each run in that file it puts the run's list in the ``Queue`` line of ``myCondor.job`` and calls ``condor_submit``, so each run is one condor cluster with one job per list. Everything else (events per job, memory and retries, output directory, logs) is set in ``myCondor.job``.

It is worth testing first by setting ``nEvents = 2000`` in ``myCondor.job`` (0 = all events) and using one or two runs.

- Obtain DST lists

All the options are in ``getFiles.sh`` and all of them are optional: they override the block at the top.
```
./getFiles.sh                                         # the settings at the top
./getFiles.sh 79516 79517                             # these runs instead of the array
./getFiles.sh --all-runs                              # every run the catalogue has for the tag and DST type
./getFiles.sh -n 50                                   # 50 DSTs per job
./getFiles.sh -t DST_TRKR_SEED -b ana571_2026p002_v001 79516
./getFiles.sh -r runs.txt                             # run numbers from a file
./getFiles.sh --from-dirs                             # search the lustre production directories instead
./getFiles.sh -f my_files.txt                         # use a list of DST names you made yourself
./getFiles_rawhit.sh 79516                            # raw-hit DSTs (DST_STREAMING_EVENT)
```
``./getFiles.sh --help`` lists everything. Any DST type can be used (``DST_TRKR_TRACKS``, ``DST_TRKR_SEED``, ``DST_TRKR_CLUSTER``, ``DST_COMBINED``, ...).

- Several DST types in one job (tracks, seeds and calorimeter, each with its own build tag)

``DST_TRKR_TRACKS`` carries no clusters. For dE/dx (``use_pid``) or the detector info, read the matching ``DST_TRKR_SEED`` (pruned clusters) in the same job, and for the calorimeter info the ``DST_CALOFITTING``. Up to two extra types are added with ``--pair-type TYPE[:BUILD_TAG[:SEGMENT_DIVISOR]]`` (``-p``):
```
./getFiles.sh -b ana573_2026p003_v001 -t DST_TRKR_TRACKS \
              -p DST_TRKR_SEED:ana571_2026p002_v001 \
              -p DST_CALOFITTING:pro001_pcdb001_v001 79516
./submitCondorJobs.sh
```
The build tag of each type is its own (``--pair-build-tag T`` is the default for the ``-p`` specs without one, otherwise the main ``-b`` tag is used). The segment divisor says how the extra type is segmented: the main segment ``S`` needs segment ``S / divisor`` of the extra type. The default is 1, the same segment (``DST_TRKR_SEED``), and 100 for the ``DST_CALO*`` types because a calo DST holds 100 tracking segments (``CALO_DIV`` at the top of ``getFiles.sh``, the same 100 as ``kCaloSegmentRatio`` in the macro), so you only add ``:N`` to change it. It does not depend on how many DSTs a job has: a job with segments 5 and 6 gets calo segment 0, one with segments 98 to 101 gets calo segments 0 and 1. A main segment that has no file in one of the types is dropped, with a warning. Every job gets up to three lists: the lines of ``jobs/run<N>.txt`` become ``list1,list2,list3``, the extra lists are in ``<set>/sublists_<type>/`` (a calo list holds the calo DSTs that cover the segments of that job, so it is short), and ``submitCondorJobs.sh`` queues them as ``dstList,dstList2,dstList3``. Without ``--pair-type`` nothing changes.
By hand: ``macro/runHFreco.sh tracks.list 1000 root/test/ 0 seed.list calo.list`` (the fifth and sixth arguments), or ``Fun4All_HF(1000, "tracks.list", "root/test/", 0, false, "seed.list", "calo.list")``. The run, the segment and what is rerun (unpack/cluster/fit) follow the first list, so put the ``DST_TRKR_TRACKS`` list first. The macro stops if a tracking-like extra list is not the same segments in the same order, or if a calo DST is missing for one of the tracking segments. Each extra list gets its own input manager (``InputManager2``, ``InputManager3``; the calo one is ``CaloInputManager``). With a calo list the macro no longer builds the calo DST path itself (the ``get_calo_info`` block with ``calo_anacdbver``); without one it still does.

Where the files come from: by default the FileCatalog. ``--all-runs`` runs
```
psql FileCatalog -c "select distinct(runnumber) from datasets where tag='<tag>' and dsttype='<type>'"
```
and each run's files come from ``CreateDstList.pl --run <run> --tag <tag> <type>`` (both need an sPHENIX node with the environment set up). Only files of the chosen species are kept. Raw-hit DSTs are not looked up in the catalogue: they are searched for in the production directories, and ``--all-runs`` does not apply to them.

Output goes to ``fileLists/`` next to the script:
```
inputDSTlists.txt                      top list: one jobs/run<N>.txt per run of this call (what condor reads)
<set>/jobs/run<N>.txt                  the sublists of run N (one condor submission)
<set>/sublists/run<N>_NNNN.list        at most dstsPerJob DSTs each = one condor job
<set>/runs/run<N>.list                 every DST found for the run
```
``<set>`` is ``<species>_<buildtag>_<dsttype>``. The top list holds the runs of the latest ``getFiles.sh`` call only, so earlier runs are not resubmitted, and the lists of those runs are rebuilt every time (picking up new segments is just rerunning).
The lists hold bare file names. Fun4All finds them through the file catalogue and the files are read where they are: nothing is copied to /tmp or the worker node.

Raw-hit DSTs: every detector stream of a segment must be read by the same job, so each sublist is one segment (one line per stream, 63 for run3). Only segments present in all streams are used, and missing ones are reported. ``dstsPerJob`` is ignored.

How many DSTs per job: all events of the DSTs in a list are processed by one job through a single input manager, so ``dstsPerJob`` trades the number of jobs against the length of each.

- Macro set up

Macro and run script are stored in ``macro/`` directory
```
Fun4All_HF.C  runHFreco.sh
```
(``macro/submitCondorJobs.sh`` and ``macro/myCondor.job`` only point to the ones in this directory.)
Currently, it supports KFParticle QA for reconstructing four resonances: $K_S^0,\ \Lambda,\ \phi,\ D^0$, conversion photon as well as various Tracking QA modules which depends on which level of DST you input.
The KFParticle selections are shared with the production and simulation macros and live in ``KFParticle_selections.C`` in the macros repository, under ``common/`` (eventually https://github.com/sPHENIX-Collaboration/macros/tree/master/common). It is included in ``Fun4All_HF.C`` as ``#include <KFParticle_selections.C>``, so ``macros/common`` must be on your ``ROOT_INCLUDE_PATH`` (sourcing the macros repository environment does this).
For KFParticle QA, if you want to enable or disable specific channel, please set the flags in the ``KFPARTICLE`` namespace, either in ``Fun4All_HF.C`` after the include and before the ``reconstruct_*_mass()`` calls, or (to change the default for everyone) in ``KFParticle_selections.C``:
```
  KFPARTICLE::run_pipi_reco = true;
  KFPARTICLE::run_ppi_reco = true;
  KFPARTICLE::run_KK_reco = true;
  KFPARTICLE::run_Kpi_reco = true;
  KFPARTICLE::run_ee_reco = true;
```
Currently, KFParticle nTuples will not be generated by default. Only QA histogram root files are generated. If you want to look into nTuples in detail, please enable this line:
```
  KFPARTICLE::save_kfpntuple = true;
```
If you want get trigger info, detector info, dEdx info, calo info in your output nTuples please enable these lines:
```
bool get_trigger_info = true;
bool get_detector_info = true;
bool get_dEdx_info = true;
bool get_calo_info = true;
```

**These flags automatically input cluster DSTs or calo DSTs in Fun4All_HF.C**

If your input is seed or track DST which do not contain cluster info, but you want to get detector info (cluster position etc.) and dEdx info, please enable 
```
bool get_detector_info = true;
bool get_dEdx_info = true;
```
Then go to ``Fun4All_HF.C`` and change cluster DST anabuild, cdbtag, version (``clus_anacdbver``) to match with your input
```c++
  if (get_dEdx_info || get_detector_info)
  {
    std::string clus_anacdbver = "ana505_2024p023_v001";
    std::string clus_file = "";
    if (runspecies=="run3pp" || runspecies=="run3auau")
    {
      clus_file = "/sphenix/lustre01/sphnxpro/production/" + runspecies + "/physics/" + clus_anacdbver + "/DST_TRKR_CLUSTER/run_"
	      + nice_rounded_down.str() + "_" + nice_rounded_up.str()
	      + "/DST_TRKR_CLUSTER_" + runspecies + "_" + clus_anacdbver + "-" + nice_runnumber.str() + "-" + nice_segment.str() + ".root";
    }
    if (runspecies=="run2pp")
    {
      clus_file = "/sphenix/lustre01/sphnxpro/production/" + runspecies + "/physics/" + clus_anacdbver + "/DST_TRKR_CLUSTER/run_"
	      + nice_rounded_down.str() + "_" + nice_rounded_up.str()
	      + "/dst/DST_TRKR_CLUSTER_" + runspecies + "_" + clus_anacdbver + "-" + nice_runnumber.str() + "-" + nice_segment.str() + ".root";
    }
    std::cout << "Input cluster DST: " << clus_file << std::endl;

    auto hitsinclus = new Fun4AllDstInputManager("ClusterInputManager");
    hitsinclus->fileopen(clus_file);
    se->registerInputManager(hitsinclus);
  }
```

If you want to do track-calo matching study, please enable 
```
bool get_calo_info = true;
```
Then go to ``Fun4All_HF.C`` and change calo DST anabuild, cdbtag, version (``calo_anacdbver``) and set the ratio between nEvents per calo DST segment and nEvents per tracking DST segment (``ratio_nCalo_over_nTrkr``, default is 10 = 100000 / 10000) to match with your input
```c++
  if (get_calo_info)
  {
    int ratio_nCalo_over_nTrkr = 10; // number of events per calo DST divided by number of events per tracking DST
    std::stringstream nice_segment_calo;
    nice_segment_calo << std::setw(5) << std::setfill('0') << to_string(segment / ratio_nCalo_over_nTrkr);

    std::string calo_anacdbver = "ana509_2024p022_v001";
    std::string calo_file = "";
    calo_file = "/sphenix/lustre01/sphnxpro/production2/" + runspecies + "/physics/calofitting/" + calo_anacdbver + "/run_"
	    + nice_rounded_down.str() + "_" + nice_rounded_up.str()
	    + "/DST_CALOFITTING_" + runspecies + "_" + calo_anacdbver + "-" + nice_runnumber.str() + "-" + nice_segment_calo.str() + ".root";
    std::cout << "Input calo DST: " << calo_file << std::endl;

    auto hitsincalo = new Fun4AllDstInputManager("CaloInputManager");
    hitsincalo->fileopen(calo_file);
    se->registerInputManager(hitsincalo);
  }
```

If want to get momentum in the secondary vertex for asymmetry study, set this flag to false
```c++
  bool extraolate_tracks_to_secondary_vertex = false;
```
Otherwise, for general analysis purpose, set it to true so that the track momentum is extraolated to the secondary vertex

- Submit jobs

``./submitCondorJobs.sh`` (see the top). It is 20 lines: read ``fileLists/inputDSTlists.txt`` and, for each run, ``sed`` the ``Queue dstList from ...`` line of ``myCondor.job`` to that run's list and ``condor_submit`` it. Change what a job does by editing ``myCondor.job`` (``nEvents``, ``nSkip``, memory, ``outDir``, ``logDir``, priority); the Queue line is the only one the script rewrites.
Output goes to ``root/<channel>/`` and, if the ``Output``/``Error`` lines in ``myCondor.job`` are uncommented, condor stdout/stderr to ``log/``.

Memory: set in ``myCondor.job`` (``request_memory``, ``retry_request_memory_increase``, ``retry_request_memory_max``). If condor evicts a job for using more memory, it is retried with more, up to the maximum, instead of being held. Look at the memory use of your first jobs and adjust there.

Output and logs: nTuples/QA files go to ``root/<set>/<channel>/``.
To run one list by hand: ``macro/runHFreco.sh fileLists/<set>/sublists/run79516_0000.list 1000 root/test/``. It exits non-zero if the macro does not run to the end, so condor sees the failure.
Set ``USE_LOCAL_INSTALL=false`` in the environment to use the release libraries instead of ``$HOME/sPHENIX/install``.

Have fun checking data! :)
