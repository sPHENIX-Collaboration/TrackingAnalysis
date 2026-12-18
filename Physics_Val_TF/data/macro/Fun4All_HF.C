#include <fun4all/Fun4AllUtils.h>
#include <G4_ActsGeom.C>
#include <G4_Global.C>
#include <G4_Magnet.C>
#include <G4_Mbd.C>
#include <GlobalVariables.C>
#include "KFParticle_selections.C"
#include <Trkr_Clustering.C>
#include <Trkr_LaserClustering.C>
#include <Trkr_Reco.C>
#include <Trkr_RecoInit.C>
#include <Trkr_TpcReadoutInit.C>
#include <Calo_Calib.C>

#include <ffamodules/CDBInterface.h>

#include <fun4all/Fun4AllDstInputManager.h>
#include <fun4all/Fun4AllDstOutputManager.h>
#include <fun4all/Fun4AllInputManager.h>
#include <fun4all/Fun4AllOutputManager.h>
#include <fun4all/Fun4AllRunNodeInputManager.h>
#include <fun4all/Fun4AllServer.h>

#include <phool/recoConsts.h>
#include <phgarfield/PHGarfield.h>
#include <tpcconditions/TpcConditionsReco.h>

#include <tpctrackreco/TpcCrossingFinder.h>
#include <tpctrackreco/TpcPolyClusterTrkrClusterConverter.h>
#include <tpctrackreco/TpcPolyTrackSeedConverter.h>
#include <tpctrackreco/Tpc_AssembledTrackReco.h>
#include <tpctrackreco/Tpc_ModuleTrackReco.h>
#include <tpctrackreco/Tpc_PolyClusterizer.h>
#include <tpctrackreco/Tpc_PolyTrackReco.h>
#include <tpctrackreco/Tpc_PolyTrackVertexer.h>

#include <trackreco/PHActsTrackProjection.h>
#include <trackreco/DSTClusterPruning.h>

#include <caloreco/RawClusterBuilderTemplate.h>

#include <nnscalemap/nnscalemap.h>

#include <stdio.h>
#include <set>
#include <string>
#include <utility>
#include <vector>

R__LOAD_LIBRARY(libfun4all.so)
R__LOAD_LIBRARY(libffamodules.so)
R__LOAD_LIBRARY(libphool.so)
R__LOAD_LIBRARY(libcdbobjects.so)
R__LOAD_LIBRARY(libPHGarfield.so)
R__LOAD_LIBRARY(libtpctrackreco.so)
R__LOAD_LIBRARY(libNNScaleMap.so)

bool IsListFile = false;
bool IsDstFile = false;
bool DoUnpacking = false;
bool DoClustering = false;
bool DoSeeding = false;
bool DoFitting = false;

void CheckDstType(const std::string inputDST)
{
  if (inputDST.find("DST_STREAMING_EVENT") != std::string::npos
   || inputDST.find("DST_COMBINED") != std::string::npos)
  {
    DoUnpacking = true;
    DoClustering = true;
    DoSeeding = true;
    DoFitting = true;
  }
  else if (inputDST.find("DST_TRKR_SEED") != std::string::npos)
  {
    DoUnpacking = false;
    DoClustering = false;
    DoSeeding = false;
    DoFitting = true;
  }
  else if (inputDST.find("DST_TRKR_TRACKS") != std::string::npos)
  {
    DoUnpacking = false;
    DoClustering = false;
    DoSeeding = false;
    DoFitting = false;
  }
  return;
}

std::string GetRunInfo(const std::string &filename)
{
  const std::vector<std::string> runspecies_patterns = {"run2pp", "run3pp", "run3auau", "run3oo"};

  boost::char_separator<char> sep("_");
  boost::tokenizer<boost::char_separator<char>> tok(filename, sep);

  for (const auto &t : tok)
  {
    for (const auto &pattern : runspecies_patterns)
    {
      if (t == pattern)
      {
        return t;
      }
    }
  }

  std::cout << "Cannot extract run info from filename!" << std::endl;
  return "";
}

// The DST names of a list file (one per line) or of a single DST file
std::vector<std::string> ReadDstNames(const std::string &input)
{
  std::vector<std::string> names;
  if (input.find(".list") != std::string::npos)
  {
    std::ifstream ifs(input);
    std::string filepath;
    while (std::getline(ifs, filepath))
    {
      if (!filepath.empty() && filepath.back() == '\r') filepath.pop_back();
      if (!filepath.empty()) names.push_back(filepath);
    }
  }
  else if (input.find(".root") != std::string::npos)
  {
    names.push_back(input);
  }
  return names;
}

// A DST_CALOFITTING DST holds this many tracking DSTs' worth of events: tracking segment S is in calo segment S / ratio
const int kCaloSegmentRatio = 100;

bool IsCaloDst(const std::string &name)
{
  return name.find("DST_CALO") != std::string::npos;
}

// Do the extra input's DSTs cover the first input's DSTs?
//  - calo DSTs: every tracking segment S needs calo segment S / kCaloSegmentRatio of the same run, in the extra list
//  - other types (e.g. DST_TRKR_SEED next to DST_TRKR_TRACKS): the same run and segment, in the same order
// Raw-hit first inputs (one line per detector stream) are not checked.
bool ExtraInputCovers(const std::vector<std::string> &first, const std::vector<std::string> &extra)
{
  if (first.empty() || first[0].find("DST_STREAMING_EVENT") != std::string::npos)
  {
    return true;
  }
  if (IsCaloDst(extra[0]))
  {
    std::set<std::pair<int, int>> available;
    for (const auto &f : extra)
    {
      available.insert(Fun4AllUtils::GetRunSegment(f));
    }
    for (const auto &f : first)
    {
      const auto rs = Fun4AllUtils::GetRunSegment(f);
      if (available.find(std::make_pair(rs.first, rs.second / kCaloSegmentRatio)) == available.end())
      {
        std::cout << "No calo DST for run " << rs.first << " segment " << rs.second / kCaloSegmentRatio << " (needed by " << f << ")" << std::endl;
        return false;
      }
    }
    return true;
  }
  if (first.size() != extra.size())
  {
    return false;
  }
  for (size_t k = 0; k < first.size(); k++)
  {
    if (Fun4AllUtils::GetRunSegment(first[k]) != Fun4AllUtils::GetRunSegment(extra[k]))
    {
      return false;
    }
  }
  return true;
}

// Optional extra input: DSTs of another type that hold the same events, e.g. DST_TRKR_SEED (the pruned clusters that dE/dx
// and the detector info need) or DST_CALOFITTING (calorimeter info) next to DST_TRKR_TRACKS. It can be a .list or one .root
// file, has its own input manager and is matched to the first one by event number. Every input can have its own build tag.
// The run, the segment and what is unpacked/clustered/fitted (CheckDstType) always follow the FIRST input, so give the
// DST_TRKR_TRACKS list first. Returns true if it was a calo input.
bool AddExtraInput(Fun4AllServer *se, const std::string &managerName, const std::string &input, const std::string &inputDST, int which)
{
  const std::vector<std::string> dstFiles1 = ReadDstNames(inputDST);
  const std::vector<std::string> dstFiles = ReadDstNames(input);
  if (dstFiles.empty())
  {
    std::cout << "Input " << which << " " << input << " has no DSTs (it must be a .list or a .root file)! Exit" << std::endl;
    gSystem->Exit(1);
  }
  if (!ExtraInputCovers(dstFiles1, dstFiles))
  {
    std::cout << "Input " << which << " does not match the first input: "
              << (IsCaloDst(dstFiles[0]) ? "a calo DST is missing" : "it must be the same segments in the same order")
              << " (" << dstFiles1.size() << " vs " << dstFiles.size() << " DSTs)! Exit" << std::endl;
    gSystem->Exit(1);
  }
  auto *in = new Fun4AllDstInputManager(managerName);
  for (const auto &dstFile : dstFiles)
  {
    std::cout << "Adding input " << which << " DST with filepath: " << dstFile << std::endl;
    in->AddFile(dstFile);
  }
  se->registerInputManager(in);
  std::cout << "Input " << which << ": " << dstFiles.size() << " DST file(s) from " << input << std::endl;
  return IsCaloDst(dstFiles[0]);
}

void Fun4All_HF(const int nEvents = 500,
                const std::string inputDST = "DST_TRKR_TRACKS_run3pp_ana573_2026p003_v001-00079516-00000.root",
                const std::string outDir = "./",
                const int nSkip = 0,
                const bool convertSeeds = false,
                const std::string inputDST2 = "",
                const std::string inputDST3 = "")
{
  using namespace KFPARTICLE;

  run_pipi_reco = false;
  run_ppi_reco = false;
  run_Lambdapi_reco = false;
  run_Kpipi_reco = false;
  run_KKpi_reco = false;
  run_Kpi_reco = true;
  run_pKpi_reco = true;
  doRescale = false;
  //get_dEdx_info = false;
  use_pid = true;
  pid_frac = 0.60;
  lf_cuts_setMinMVTXhits = 1;

  auto se = Fun4AllServer::instance();
  se->Verbosity(1);
  // se->VerbosityDownscale(500);
  auto rc = recoConsts::instance();

  if (inputDST.find(".list") != std::string::npos)
  {
    IsListFile = true;
    std::cout << "Input is list file" << std::endl;
  }
  if (inputDST.find(".root") != std::string::npos)
  {
    IsDstFile = true;
    std::cout << "Input is dst file" << std::endl;
  }
  if (!IsListFile && !IsDstFile)
  {
    std::cout << "Check your input! Exit" << std::endl;
    gSystem->Exit(0);
  }

  int runnumber = std::numeric_limits<int>::quiet_NaN();
  int segment = std::numeric_limits<int>::quiet_NaN();
  std::string runspecies = "";

  if (IsListFile)
  {
    std::ifstream ifs(inputDST);
    std::string filepath;
    std::vector<std::string> dstFiles;
    while (std::getline(ifs, filepath))
    {
      if (!filepath.empty() && filepath.back() == '\r') filepath.pop_back();
      if (!filepath.empty()) dstFiles.push_back(filepath);
    }
    if (dstFiles.empty())
    {
      std::cout << "Input list " << inputDST << " is empty! Exit" << std::endl;
      gSystem->Exit(1);
    }

    // Raw-hit DSTs (DST_STREAMING_EVENT): each line is a different detector stream of the same
    // events, so every line gets its own input manager and they run in step (original behaviour).
    // Any other DST type: the lines are different segments of one stream, so a list with more
    // than one line goes into ONE input manager that reads the files one after the other.
    const bool groupIntoOneManager = dstFiles.size() > 1 && dstFiles[0].find("DST_STREAMING_EVENT") == std::string::npos;

    Fun4AllDstInputManager *listin = nullptr;
    int i = 0;
    for (const auto &dstFile : dstFiles)
    {
      std::cout << "Adding DST with filepath: " << dstFile << std::endl;
      if (i == 0)
      {
        std::pair<int, int> runseg = Fun4AllUtils::GetRunSegment(dstFile);
        runnumber = runseg.first;
        segment = runseg.second;
        runspecies = GetRunInfo(dstFile);
        CheckDstType(dstFile);
      }
      if (groupIntoOneManager)
      {
        if (listin == nullptr)
        {
          listin = new Fun4AllDstInputManager("InputManager");
          se->registerInputManager(listin);
        }
        listin->AddFile(dstFile);
      }
      else
      {
        std::string inputname = "InputManager" + std::to_string(i);
        auto *hitsin = new Fun4AllDstInputManager(inputname);
        hitsin->fileopen(dstFile);
        se->registerInputManager(hitsin);
      }
      i++;
    }
    if (groupIntoOneManager)
    {
      std::cout << "Read " << dstFiles.size() << " DST files through one input manager; run " << runnumber << ", first segment " << segment << std::endl;
    }
  }

  if (IsDstFile)
  {
    std::pair<int, int> runseg = Fun4AllUtils::GetRunSegment(inputDST);
    runnumber = runseg.first;
    segment = runseg.second;
    runspecies = GetRunInfo(inputDST);

    CheckDstType(inputDST);

    auto *hitsin = new Fun4AllDstInputManager("InputManager");
    hitsin->fileopen(inputDST);
    se->registerInputManager(hitsin);
  }

  // Optional extra inputs (see AddExtraInput): inputDST2 and inputDST3, e.g. DST_TRKR_SEED and DST_CALOFITTING
  bool caloFromList = false;  // a DST_CALOFITTING input was given, so the calo DST need not be looked for below
  {
    int nExtra = 1;
    for (const std::string &extra : {inputDST2, inputDST3})
    {
      nExtra++;
      if (extra.empty()) continue;
      const std::vector<std::string> names = ReadDstNames(extra);
      const bool calo = !names.empty() && IsCaloDst(names[0]);
      if (calo && caloFromList)
      {
        std::cout << "Two calo inputs were given! Exit" << std::endl;
        gSystem->Exit(1);
      }
      const std::string managerName = calo ? "CaloInputManager" : "InputManager" + std::to_string(nExtra);
      caloFromList = AddExtraInput(se, managerName, extra, inputDST, nExtra) || caloFromList;
    }
  }

  rc->set_IntFlag("RUNNUMBER", runnumber);
  rc->set_IntFlag("RUNSEGMENT", segment);
  rc->set_uint64Flag("TIMESTAMP", runnumber);

  Enable::CDB = true;
  rc->set_StringFlag("CDB_GLOBALTAG", "newcdbtag");// 2026p002_v001
  rc->set_uint64Flag("TIMESTAMP", runnumber);

  std::stringstream nice_runnumber;
  nice_runnumber << std::setw(8) << std::setfill('0') << to_string(runnumber);

  int rounded_up = 100 * (std::ceil((float)(runnumber+0.1) / 100));
  std::stringstream nice_rounded_up;
  nice_rounded_up << std::setw(8) << std::setfill('0') << to_string(rounded_up);

  int rounded_down = 100 * (std::floor((float)(runnumber+0.1) / 100));
  std::stringstream nice_rounded_down;
  nice_rounded_down << std::setw(8) << std::setfill('0') << to_string(rounded_down);

  std::stringstream nice_segment;
  nice_segment << std::setw(5) << std::setfill('0') << to_string(segment);

  std::stringstream nice_skip;
  nice_skip << std::setw(5) << std::setfill('0') << to_string(nSkip);

  if (get_calo_info && !caloFromList)  // with a calo DST list (inputDST2/inputDST3) the list is the calo input
  {
    int ratio_nCalo_over_nTrkr = kCaloSegmentRatio; // number of events per calo DST divided by number of events per tracking DST
    std::stringstream nice_segment_calo;
    nice_segment_calo << std::setw(5) << std::setfill('0') << to_string(segment / ratio_nCalo_over_nTrkr);

    std::string calo_anacdbver = "pro001_pcdb001_v001";
    std::string calo_file = "";
    calo_file = "/sphenix/lustre01/sphnxpro/production/" + runspecies + "/physics/" + calo_anacdbver + "/DST_CALOFITTING/run_" + nice_rounded_down.str() + "_" + nice_rounded_up.str() + "/DST_CALOFITTING_" + runspecies + "_" + calo_anacdbver + "-" + nice_runnumber.str() + "-" + nice_segment_calo.str() + ".root";
    std::cout << "Input calo DST: " << calo_file << std::endl;

    auto hitsincalo = new Fun4AllDstInputManager("CaloInputManager");
    hitsincalo->fileopen(calo_file);
    se->registerInputManager(hitsincalo);
  }

  std::string geofile = CDBInterface::instance()->getUrl("Tracking_Geometry");

  Fun4AllRunNodeInputManager *ingeo = new Fun4AllRunNodeInputManager("GeoIn");
  ingeo->AddFile(geofile);
  se->registerInputManager(ingeo);

  // set flags
  TRACKING::streaming_mode = true;

  Enable::MVTX_APPLYMISALIGNMENT = true;
  ACTSGEOM::mvtx_applymisalignment = Enable::MVTX_APPLYMISALIGNMENT;

  // distortion calibration mode
  /*
   * set to true to enable residuals in the TPC with
   * TPC clusters not participating to the ACTS track fit
   */
  G4TRACKING::SC_CALIBMODE = false;

  TpcReadoutInit(runnumber);
  // these lines show how to override the drift velocity and time offset values set in TpcReadoutInit
  // G4TPC::tpc_drift_velocity_reco = 0.0073844; // cm/ns
  // TpcClusterZCrossingCorrection::_vdrift = G4TPC::tpc_drift_velocity_reco;
  // G4TPC::tpc_tzero_reco = -5*50;  // ns
  std::cout << " run: " << runnumber << " samples: " << TRACKING::reco_tpc_maxtime_sample << " pre: " << TRACKING::reco_tpc_time_presample << " vdrift: " << G4TPC::tpc_drift_velocity_reco << std::endl;

  G4TPC::REJECT_LASER_EVENTS = true;
  // Flag for running the tpc hit unpacker with zero suppression on
  TRACKING::tpc_zero_supp = true;

  G4TPC::sampa_tzero_bias = 0;

  TRACKING::use_slim_tracks = true;

  G4TPC::ENABLE_MODULE_EDGE_CORRECTIONS = false;

  // to turn on the default static corrections, enable the two lines below
  G4TPC::ENABLE_STATIC_CORRECTIONS = false;
  G4TPC::USE_PHI_AS_RAD_STATIC_CORRECTIONS = false;

  // to turn on the average corrections, enable the three lines below
  // note: these are designed to be used only if static corrections are also applied
  G4TPC::ENABLE_AVERAGE_CORRECTIONS = false;
  G4TPC::USE_PHI_AS_RAD_AVERAGE_CORRECTIONS = false;
  // to use a custom file instead of the database file:
  G4TPC::average_correction_filename = CDBInterface::instance()->getUrl("TPC_LAMINATION_FIT_CORRECTION");

  G4MAGNET::magfield_rescale = 1;
  TrackingInit();

  output_dir = "./"; // Top dir of where the output nTuples will be written
  trailer = "_" + nice_runnumber.str() + "_" + nice_segment.str() + "_" + nice_skip.str() + ".root";

  if (DoUnpacking)
  {
    for (int felix = 0; felix < 6; felix++)
    {
      Mvtx_HitUnpacking(std::to_string(felix));
    }
    for (int server = 0; server < 8; server++)
    {
      Intt_HitUnpacking(std::to_string(server));
    }
    std::ostringstream ebdcname;
    if (runspecies == "run3pp" || runspecies == "run3auau" || runspecies == "run3oo")
    {
      for (int ebdc = 0; ebdc < 24; ebdc++)
      {
        for (int endpoint = 0; endpoint < 2; endpoint++)
        {
          ebdcname.str("");
          if (ebdc < 10)
          {
            ebdcname << "0";
          }
          ebdcname << ebdc << "_" << endpoint;
          Tpc_HitUnpacking(ebdcname.str());
        }
      }
    }
    if (runspecies == "run2pp")
    {
      for (int ebdc = 0; ebdc < 24; ebdc++)
      {
        ebdcname.str("");
        if (ebdc < 10)
        {
          ebdcname << "0";
        }
        ebdcname << ebdc;
        Tpc_HitUnpacking(ebdcname.str());
      }
    }

    Micromegas_HitUnpacking();
  }

  if (DoClustering)
  {
      Mvtx_Clustering();

      Intt_Clustering();

      Tpc_LaserEventIdentifying();

      Micromegas_Clustering();

      Reject_Laser_Events();
  }

  if (DoSeeding)
  {
    Tracking_Reco_SiliconSeed_run2pp();

    auto *converter = new TrackSeedTrackMapConverter("SiliconSeedToSvtxTrackMap");
    converter->setTrackSeedName("SiliconTrackSeedContainer");
    converter->setTrackMapName("SiliconSvtxTrackMap");
    converter->setClusterMapName("TRKR_CLUSTER");
    se->registerSubsystem(converter);

    auto *finder_svx = new PHSimpleVertexFinder("SiliconVertexFinder");
    finder_svx->Verbosity(0);
    finder_svx->setDcaCut(0.5);
    finder_svx->setTrackPtCut(0.1);
    finder_svx->setBeamSpotCutX(-0.2, 0.2);
    finder_svx->setBeamSpotCutY(-0.2, 0.2);
    finder_svx->setRequireMVTX(true);
    finder_svx->setNmvtxRequired(2);
    finder_svx->setRequireINTT(true);
    finder_svx->setNinttRequired(1);
    finder_svx->setTrackQualityCut(10000000000.0);
    finder_svx->setOutlierPairCut(0.75);
    finder_svx->setTrackMapName("SiliconSvtxTrackMap");
    finder_svx->setVertexMapName("SiliconSvtxVertexMap");
    se->registerSubsystem(finder_svx);

    se->registerSubsystem(new TpcConditionsReco());
    // Shared drift model for the crossing finder and the polyclusterizer;
    // must be registered after TpcConditionsReco and before the polyseeding modules.
    auto *garfield = new PHGarfield();
    se->registerSubsystem(garfield);

    se->registerSubsystem(new Tpc_ModuleTrackReco());     // makes TPC_MODULETRACKS
    se->registerSubsystem(new Tpc_AssembledTrackReco());  // makes TPC_ASSEMBLEDTRACKS

    auto *crossingFinder = new TpcCrossingFinder();
    crossingFinder->Verbosity(0);
    crossingFinder->setInputNodeName("TPC_ASSEMBLEDTRACKS");
    crossingFinder->setOutputNodeName("TPC_CROSSING_DECISIONS");
    crossingFinder->setVertexMapNodeName("SiliconSvtxVertexMap");  // optional, configurable
    se->registerSubsystem(crossingFinder);

    auto *cluster = new Tpc_PolyClusterizer();  // makes TPC_POLYCLUSTERS
    se->registerSubsystem(cluster);

    se->registerSubsystem(new Tpc_PolyTrackReco());      // makes TPC_POLYTRACKS
    se->registerSubsystem(new Tpc_PolyTrackVertexer());  // makes TPC_POLYTRACKVERTICES

    se->registerSubsystem(new TpcPolyTrackSeedConverter());           // converts TPC_POLYTRACKS to TpcTrackSeed
    se->registerSubsystem(new TpcPolyClusterTrkrClusterConverter());  // converts TPC_POLYCLUSTERS to TRKR_CLUSTER

    Tracking_Reco_TrackMatching_run2pp();

    auto *clusterPruner = new DSTClusterPruning("DSTClusterPruning");
    clusterPruner->pruneAllSeeds();
    se->registerSubsystem(clusterPruner);

    auto convertertpc = new TrackSeedTrackMapConverter("TpcSeedConverter");
    // Default set to full SvtxTrackSeeds. Can be set to
    // SiliconTrackSeedContainer or TpcTrackSeedContainer
    convertertpc->setTrackSeedName("TpcTrackSeedContainer");
    convertertpc->setTrackMapName("TpcSvtxTrackMap");
    convertertpc->setFieldMap(G4MAGNET::magfield_tracking);
    convertertpc->Verbosity(0);
    se->registerSubsystem(convertertpc);

    auto findertpc = new PHSimpleVertexFinder("TpcSimpleVertexFinder");
    findertpc->Verbosity(0);
    findertpc->setDcaCut(0.5);
    findertpc->setTrackPtCut(0.2);
    findertpc->setBeamLineCut(1);
    findertpc->setTrackQualityCut(1000000000);
    // findertpc->setNmvtxRequired(3);
    findertpc->setRequireMVTX(false);
    findertpc->setOutlierPairCut(0.1);
    findertpc->setTrackMapName("TpcSvtxTrackMap");
    findertpc->setVertexMapName("TpcSvtxVertexMap");
    se->registerSubsystem(findertpc);
  }

  if (DoFitting)
  {
    Tracking_Reco_SiTpcTrackMatching_run2pp("TRKR_CLUSTER_SEED");
    Tracking_Reco_TrackFit_run2pp("", "TRKR_CLUSTER_SEED");
    //Tracking_Reco_Vertex_run2pp("TRKR_CLUSTER_SEED");
    
    auto *se = Fun4AllServer::instance();
    int verbosity = std::max(Enable::VERBOSITY, Enable::TRACKING_VERBOSITY);

    auto *finder = new PHSimpleVertexFinder;
    finder->Verbosity(verbosity);
    finder->setTrkrClusterContainerName("TRKR_CLUSTER_SEED");
    // new cuts
    finder->setDcaCut(0.05);
    finder->setTrackPtCut(0.1);
    finder->setBeamLineCut(1);
    finder->setBeamSpotCutX(-0.2, 0.2);
    finder->setBeamSpotCutY(-0.2, 0.2);
    finder->setTrackQualityCut(500);
    finder->setRequireMVTX(true);
    finder->setRequireINTT(true);
    finder->setNmvtxRequired(2);
    finder->setNinttRequired(1);
    finder->setOutlierPairCut(0.075);
    finder->set_pp_mode(TRACKING::streaming_mode);
    se->registerSubsystem(finder);

    if (!G4TRACKING::convert_seeds_to_svtxtracks)
    {
      // Propagate track positions to the vertex position
      auto *vtxProp = new PHActsVertexPropagator;
      vtxProp->Verbosity(verbosity);
      vtxProp->fieldMap(G4MAGNET::magfield_tracking);
      se->registerSubsystem(vtxProp);
    }
  }

  if (get_calo_info)
  {
    std::cout << "Begin my calo reco" << std::endl;

    Process_Calo_Calib();

    Global_Reco();

    bool doEMcalRadiusCorr = true;
    auto projection = new PHActsTrackProjection("CaloProjection");
    if (doEMcalRadiusCorr)
    {
        projection->setLayerRadius(SvtxTrack::CEMC, cemc_proj_radius);
    }
    se->registerSubsystem(projection);

    //////////////////
    // Clusters
    std::cout << "Building clusters" << std::endl;
    RawClusterBuilderTemplate *ClusterBuilder = new RawClusterBuilderTemplate("EmcRawClusterBuilderTemplate");
    ClusterBuilder->Detector("CEMC");
    ClusterBuilder->set_UseDetailedGeometry(true);
    ClusterBuilder->set_threshold_energy(0.070); // for when using basic calibration
    std::string emc_prof = getenv("CALIBRATIONROOT");
    emc_prof += "/EmcProfile/CEMCprof_Thresh30MeV.root";
    // ClusterBuilder->set_UseAltZVertex(3); //0: GlobalVertexMap, 1: MbdVertexMap, 2: Nothing, 3: G4TruthInfo
    ClusterBuilder->LoadProfile(emc_prof);
    ClusterBuilder->set_UseTowerInfo(1); // to use towerinfo objects rather than old RawTower
    se->registerSubsystem(ClusterBuilder);
  }

  if (doRescale)
  {
    std::string momReweightFile = "/sphenix/u/cdean/analysis/NNScaleMap/run" + to_string(runnumber) + "/kappa_lookup.csv";

    auto* momScale = new NNScaleMap("NNScaleMap");
    momScale->setUseCDB(false);  // NNScaleMap defaults to CDB lookup; use the fixed local file instead
    momScale->setKappaLookupFile(momReweightFile.c_str());
    momScale->setOutputTrackMapName(momReweightTrackMap.c_str());
    momScale->setScaleCovariance(true);
    se->registerSubsystem(momScale);
  }

  output_dir = outDir;

  get_detector_info = true;

  if (run_pipi_reco) create_hf_directories(pipi_reconstruction_name, pipi_output_dir, pipi_output_reco_file);
  if (run_KK_reco) create_hf_directories(KK_reconstruction_name, KK_output_dir, KK_output_reco_file);
  if (run_ppi_reco) create_hf_directories(ppi_reconstruction_name, ppi_output_dir, ppi_output_reco_file);
  if (run_Kpi_reco) create_hf_directories(Kpi_reconstruction_name, Kpi_output_dir, Kpi_output_reco_file);
  if (run_Kpipi_reco) create_hf_directories(Kpipi_reconstruction_name, Kpipi_output_dir, Kpipi_output_reco_file);
  if (run_KKpi_reco) create_hf_directories(KKpi_reconstruction_name, KKpi_output_dir, KKpi_output_reco_file);
  if (run_pKpi_reco) create_hf_directories(pKpi_reconstruction_name, pKpi_output_dir, pKpi_output_reco_file);
  if (run_Lambdapi_reco) create_hf_directories(Lambdapi_reconstruction_name, Lambdapi_output_dir, Lambdapi_output_reco_file);
  if (run_ee_reco) create_hf_directories(ee_reconstruction_name, ee_output_dir, ee_output_reco_file);

  if (run_pipi_reco || run_KK_reco || run_ppi_reco || run_Kpi_reco || run_Kpipi_reco || run_KKpi_reco || run_pKpi_reco || run_Lambdapi_reco || run_ee_reco) init_kfp_dependencies();

  if (run_pipi_reco) reconstruct_pipi_mass();
  if (run_KK_reco) reconstruct_KK_mass();
  if (run_ppi_reco) reconstruct_ppi_mass();
  if (run_Kpi_reco) reconstruct_Kpi_mass();
  if (run_Kpipi_reco) reconstruct_Kpipi_mass();
  if (run_KKpi_reco) reconstruct_KKpi_mass();
  if (run_pKpi_reco) reconstruct_pKpi_mass();
  if (run_Lambdapi_reco) reconstruct_Lambdapi_mass();
  if (run_ee_reco) reconstruct_ee_mass();

  se->skip(nSkip);
  se->run(nEvents);
  se->End();
  se->PrintTimer();

  if (run_pipi_reco) end_kfparticle(pipi_output_reco_file, pipi_output_dir);
  if (run_KK_reco) end_kfparticle(KK_output_reco_file, KK_output_dir);
  if (run_ppi_reco) end_kfparticle(ppi_output_reco_file, ppi_output_dir);
  if (run_Kpi_reco) end_kfparticle(Kpi_output_reco_file, Kpi_output_dir);
  if (run_Kpipi_reco) end_kfparticle(Kpipi_output_reco_file, Kpipi_output_dir);
  if (run_KKpi_reco) end_kfparticle(KKpi_output_reco_file, KKpi_output_dir);
  if (run_pKpi_reco) end_kfparticle(pKpi_output_reco_file, pKpi_output_dir);
  if (run_Lambdapi_reco) end_kfparticle(Lambdapi_output_reco_file, Lambdapi_output_dir);
  if (run_ee_reco) end_kfparticle(ee_output_reco_file, ee_output_dir);

  //delete se;

  std::cout << "Finished" << std::endl;
  gSystem->Exit(0);
}
