//--- Author: Adeeb Saed
//--- Date: 12-06-2026
//--- Module: PV.cc
//---
//--- Overview: 
//--- Fun4All analysis of reconstructed primary vertices, with optional
//--- KFParticle comparisons and simulation truth bookkeeping.
//--- PV consumes SvtxVertexMap and SvtxTrackMap populated by upstream subsystems.
//--- It does not invoke PHSimpleVertexFinder or propagate SvtxTracks itself. The
//--- Fun4All macro determines which vertex reconstruction and propagation steps
//--- run before this module; the stored observables use the resulting track states.
//---
//--- Analysis Paths:
//--- SVF: inspect every non-null vertex in the supplied SvtxVertexMap and its
//--- retrievable, silicon-seeded associated tracks. The SVF prefix identifies
//--- the intended upstream finder, not a finder instantiated by this class.
//--- CPV(BC): optionally call KFVertex::ConstructPrimaryVertex with all retained
//--- silicon-seeded tracks in each crossing.
//--- CPV(SVF): optionally call the same routine with the retained tracks
//--- associated with each supplied SVF vertex.
//---
//--- Controls and Input Requirements:
//--- SvtxVertexMap and SvtxTrackMap are required; either missing node causes
//--- ABORTEVENT before the event trees are filled.
//--- Seed pointers are used when available; SiliconTrackSeedContainer and
//--- TpcTrackSeedContainer provide fallback lookup by seed ID for newer track objects.
//--- RUN_CONSTRUCT_PRIMARY_VERTEX enables both CPV paths when nonzero; an absent
//--- flag disables them. Their branches still exist when the paths are disabled.
//--- Truth calculations require BOTH G4TruthInfo and SvtxPHG4ParticleMap.
//--- IS_SIMULATION (default false) controls the output-directory selection and
//--- the explicit truth-tree Write() in End(), not the truth calculation guard.
//--- setVtxConfig() supplies metadata only: those values do not apply SVF cuts
//--- inside this module or configure the upstream vertex finder.
//--- 
//--- Output Conventions:
//--- reco_vertexTree and truth_vertexTree are filled once per event that reaches
//--- the end of process_event(). SVF_cfg_Tree is filled and written once in Init().
//--- Coordinates, DCAs and position errors retain the input/framework length
//--- unit (cm); no conversion to microns is performed here. Momenta retain GeV,
//--- phi is in radians, eta is dimensionless, and measured execution times are ms.
//--- Truth time is copied from PHG4VtxPoint and converted to crossing number using
//--- sphenix_constants::time_between_crossings in the same time units.
//--- Crossing arrays follow ascending crossing keys. SVF arrays follow non-null
//--- vertex-map entries, with nested track arrays ordered by retained track IDs.
//--- Truth-only subsets and flattened matching diagnostics have separate indexing
//--- described beside their branches; they must not be assumed to align blindly.
//--- SVF associated-track counts do not identify which pairwise PCA contributions
//--- survived the upstream finder's outlier selection. CPV track arrays instead
//--- retain tracks with true final vtxFlags, separately from GetNContributors().
 
#include "PV.h"
#include <globalvertex/SvtxVertexMap.h>
#include <globalvertex/SvtxVertex.h>
#include <phool/getClass.h>
#include <phool/recoConsts.h>
#include <phool/sphenix_constants.h>
#include <cmath>
#include <limits>
#include <Acts/Definitions/Algebra.hpp>
#include <trackbase_historic/TrackAnalysisUtils.h> 
#include <trackbase_historic/SvtxTrackMap.h>
#include <kfparticle_sphenix/KFParticle_sPHENIX.h>
#include <KFParticle.h>
#include <KFVertex.h>
#include <fun4all/Fun4AllReturnCodes.h>
#include <phool/PHCompositeNode.h>
#include <TFile.h>  
#include <TTree.h>  
#include <vector>
#include <TVector3.h>
#include <chrono>
#include <g4main/PHG4TruthInfoContainer.h>
#include <g4main/PHG4Particle.h>
#include <g4main/PHG4VtxPoint.h>
#include <trackbase_historic/SvtxPHG4ParticleMap.h>
#include <trackbase_historic/TrackSeed.h>
#include <trackbase_historic/TrackSeedContainer.h>

//--- Construct the named Fun4All subsystem; output is opened in Init()
PV::PV(const std::string &name):
 SubsysReco(name)
{
  std::cout << "PV::PV(const std::string &name) Calling ctor" << std::endl;
}

//--- Close and release the output file if it was allocated
PV::~PV()
{
  std::cout << "PV::~PV() Calling dtor" << std::endl;
  if (m_outfile)  
  {
    m_outfile->Close();
    delete m_outfile;
  }
}

//--- Open the output file, book tree branches, and persist configuration.
//--- Configure the module before this callback: SVF_cfg_Tree records the member
//--- values present at initialization, rather than reading the upstream finder.
int PV::Init(PHCompositeNode * /*topNode*/)
{
  std::cout << "PV::Init(PHCompositeNode *topNode) Initializing" << std::endl;

  //--- Read the output-mode flag. Missing IS_SIMULATION selects the data path.
  recoConsts *rc = recoConsts::instance();

  bool is_sim = false;
  if (rc->FlagExist("IS_SIMULATION"))
  {
    is_sim = rc->get_IntFlag("IS_SIMULATION");
  }

  //--- Before compiling, update the outdir assignment to an existing directory where you have write permission.
  std::string outdir;
  
  if (is_sim)
  {
    outdir = "/path_to_simulation_output_directory/"; 
  }
  else
  {
    outdir = "/path_to_data_output_directory/";
  }

  std::string outfilename =
    outdir + "PV_output_ChiCut_" +
    std::to_string(static_cast<int>(m_ChiCut)) + "_" + m_VtxConfigLabel + ".root";

  //--- RECREATE replaces an existing file with this name. The filename contains
  //--- the integer-converted ChiCut and the caller-supplied configuration label.
  m_outfile = new TFile(outfilename.c_str(), "RECREATE");

  //--- Book all three trees even when truth or CPV calculations are unavailable.
  //--- Empty optional branches indicate an inactive/unavailable analysis path.
  m_reco_tree = new TTree("reco_vertexTree", "Reconstructed Primary Vertex Information");
  m_truth_tree = new TTree("truth_vertexTree", "Truth Primary Vertex Information");
  m_SVF_cfg_tree = new TTree("SVF_cfg_Tree", "SVF Configuration Information");

  //--- Crossing-level reconstructed records: outer index is the ascending crossing
  //--- key in tracks_by_bc. Nested IDs, pT, eta and phi contain silicon-seeded tracks
  //--- in input track-map traversal order. No local pT or quality cut is applied to
  //--- this crossing inventory. It is not restricted to vertex-associated tracks.
  m_reco_tree->Branch("event_bunch_crossings", &m_event_bunch_crossings);
  m_reco_tree->Branch("tracks_per_bunch_crossing", &m_tracks_per_bunch_crossing);
  m_reco_tree->Branch("all_tracks_per_bunch_crossing_pT", &m_all_tracks_per_bunch_crossing_pT);
  m_reco_tree->Branch("all_tracks_per_bunch_crossing_eta", &m_all_tracks_per_bunch_crossing_eta);
  m_reco_tree->Branch("all_tracks_per_bunch_crossing_phi", &m_all_tracks_per_bunch_crossing_phi);
  m_reco_tree->Branch("trackIDs_per_bunch_crossing", &m_trackIDs_per_bunch_crossing);
  m_reco_tree->Branch("n_vertices", &m_n_vertices, "n_vertices/I"); 
  m_reco_tree->Branch("SVF_BC", &m_SVF_BC);
  m_reco_tree->Branch("SVF_vertex_x", &m_SVF_vertex_x); 
  m_reco_tree->Branch("SVF_vertex_y", &m_SVF_vertex_y); 
  m_reco_tree->Branch("SVF_vertex_z", &m_SVF_vertex_z);
  m_reco_tree->Branch("SVF_vertex_x_error", &m_SVF_vertex_x_error);
  m_reco_tree->Branch("SVF_vertex_y_error", &m_SVF_vertex_y_error);
  m_reco_tree->Branch("SVF_vertex_z_error", &m_SVF_vertex_z_error);
  m_reco_tree->Branch("SVF_trackIDs", &m_SVF_trackIDs); 
  m_reco_tree->Branch("SVF_track_pT", &m_SVF_track_pT);
  m_reco_tree->Branch("SVF_track_eta", &m_SVF_track_eta);
  m_reco_tree->Branch("SVF_track_phi", &m_SVF_track_phi);
  m_reco_tree->Branch("SVF_vertex_chisq", &m_SVF_vertex_chisq);
  m_reco_tree->Branch("SVF_vertex_ndof", &m_SVF_vertex_ndof);
  m_reco_tree->Branch("SVF_vertex_ACTS_DCA_t", &m_SVF_vertex_ACTS_DCA_t);
  m_reco_tree->Branch("SVF_vertex_ACTS_DCA_t_error", &m_SVF_vertex_ACTS_DCA_t_error);
  m_reco_tree->Branch("SVF_vertex_ACTS_DCA_l", &m_SVF_vertex_ACTS_DCA_l);
  m_reco_tree->Branch("SVF_vertex_ACTS_DCA_l_error", &m_SVF_vertex_ACTS_DCA_l_error);

  //--- CPV(SVF): one result per processed SVF vertex when CPV is enabled. Nested
  //--- kinematics and DCA arrays contain only tracks with true final vtxFlags.
  m_reco_tree->Branch("CPV_SVF_BC", &m_CPV_SVF_BC);
  m_reco_tree->Branch("CPV_SVF_vertex_x", &m_CPV_SVF_vertex_x);
  m_reco_tree->Branch("CPV_SVF_vertex_y", &m_CPV_SVF_vertex_y);
  m_reco_tree->Branch("CPV_SVF_vertex_z", &m_CPV_SVF_vertex_z);
  m_reco_tree->Branch("CPV_SVF_track_pT",&m_CPV_SVF_track_pT);
  m_reco_tree->Branch("CPV_SVF_track_eta",&m_CPV_SVF_track_eta);
  m_reco_tree->Branch("CPV_SVF_track_phi",&m_CPV_SVF_track_phi);
  m_reco_tree->Branch("CPV_SVF_vertex_chisq", &m_CPV_SVF_vertex_chisq);
  m_reco_tree->Branch("CPV_SVF_vertex_ndof", &m_CPV_SVF_vertex_ndof);
  m_reco_tree->Branch("CPV_SVF_n_vertex_contributors", &m_CPV_SVF_n_vertex_contributors);
  m_reco_tree->Branch("CPV_SVF_difference_contributors_true_vtxFlags",&m_CPV_SVF_difference_contributors_true_vtxFlags);
  m_reco_tree->Branch("CPV_SVF_vertex_KFP_DCA_t", &m_CPV_SVF_vertex_KFP_DCA_t);
  m_reco_tree->Branch("CPV_SVF_vertex_KFP_DCA_t_error", &m_CPV_SVF_vertex_KFP_DCA_t_error);

  //--- CPV(BC): one result per retained crossing when CPV is enabled. 
  m_reco_tree->Branch("CPV_BC", &m_CPV_BC);
  m_reco_tree->Branch("CPV_BC_vertex_x", &m_CPV_BC_vertex_x);
  m_reco_tree->Branch("CPV_BC_vertex_y", &m_CPV_BC_vertex_y);
  m_reco_tree->Branch("CPV_BC_vertex_z", &m_CPV_BC_vertex_z);
  m_reco_tree->Branch("CPV_BC_track_pT",&m_CPV_BC_track_pT);
  m_reco_tree->Branch("CPV_BC_track_eta",&m_CPV_BC_track_eta);
  m_reco_tree->Branch("CPV_BC_track_phi",&m_CPV_BC_track_phi);
  m_reco_tree->Branch("CPV_BC_vertex_chisq", &m_CPV_BC_vertex_chisq);
  m_reco_tree->Branch("CPV_BC_vertex_ndof", &m_CPV_BC_vertex_ndof);
  m_reco_tree->Branch("CPV_BC_n_vertex_contributors", &m_CPV_BC_n_vertex_contributors);
  m_reco_tree->Branch("CPV_BC_difference_contributors_true_vtxFlags", &m_CPV_BC_difference_contributors_true_vtxFlags);
  m_reco_tree->Branch("CPV_BC_vertex_KFP_DCA_t", &m_CPV_BC_vertex_KFP_DCA_t);
  m_reco_tree->Branch("CPV_BC_vertex_KFP_DCA_t_error", &m_CPV_BC_vertex_KFP_DCA_t_error);

  //--- Timing vectors: SVF has one externally supplied value per processed event
  //--- (or -1 if unavailable). CPV timings are per call, not whole-event runtimes.
  m_reco_tree->Branch("SVF_execution_time_ms", &m_SVF_execution_time_ms);
  m_reco_tree->Branch("CPV_SVF_execution_time_ms", &m_CPV_SVF_execution_time_ms);
  m_reco_tree->Branch("CPV_BC_execution_time_ms", &m_CPV_BC_execution_time_ms);

  //--- Truth vertex arrays contain only primary truth vertices whose finite-time
  //--- crossing appears in the retained reconstructed-track inventory. This is a
  //--- crossing-presence condition, not a reconstructed-vertex or position match.
  m_truth_tree->Branch("truth_primary_vertex_id", &m_truth_primary_vertex_id);
  m_truth_tree->Branch("truth_vertex_BC", &m_truth_vertex_BC);
  m_truth_tree->Branch("truth_vertex_embed_id", &m_truth_vertex_embed_id);
  m_truth_tree->Branch("truth_vertex_x", &m_truth_vertex_x);
  m_truth_tree->Branch("truth_vertex_y", &m_truth_vertex_y);
  m_truth_tree->Branch("truth_vertex_z", &m_truth_vertex_z);
  m_truth_tree->Branch("truth_vertex_t", &m_truth_vertex_t);

  //--- Truth classification counters are per SVF vertex or per retained crossing,
  //--- respectively, and are populated only when both truth nodes are available.
  m_truth_tree->Branch("n_total_SVF_tracks", &m_n_total_SVF_tracks);
  m_truth_tree->Branch("n_total_SVF_tracks_primary_matched", &m_n_total_SVF_tracks_primary_matched);
  m_truth_tree->Branch("n_total_SVF_tracks_secondary_matched", &m_n_total_SVF_tracks_secondary_matched);
  m_truth_tree->Branch("n_total_SVF_tracks_unmatched", &m_n_total_SVF_tracks_unmatched);
  m_truth_tree->Branch("n_total_BC_tracks", &m_n_total_BC_tracks);
  m_truth_tree->Branch("n_total_BC_tracks_primary_matched", &m_n_total_BC_tracks_primary_matched);
  m_truth_tree->Branch("n_total_BC_tracks_secondary_matched", &m_n_total_BC_tracks_secondary_matched);
  m_truth_tree->Branch("n_total_BC_tracks_unmatched", &m_n_total_BC_tracks_unmatched);

  //--- Crossing truth kinematics preserve reconstructed-track ordering with -999
  //--- for missing matches. truth_class is 0 (unmatched), 1 (sPHENIX primary), or
  //--- 2 (not an sPHENIX primary/secondary). SVF truth kinematics below instead contain
  //--- matched tracks only, without placeholders for unmatched tracks.
  m_truth_tree->Branch("all_tracks_per_bunch_crossing_truth_pT", &m_all_tracks_per_bunch_crossing_truth_pT);
  m_truth_tree->Branch("all_tracks_per_bunch_crossing_truth_eta", &m_all_tracks_per_bunch_crossing_truth_eta);
  m_truth_tree->Branch("all_tracks_per_bunch_crossing_truth_phi", &m_all_tracks_per_bunch_crossing_truth_phi);
  m_truth_tree->Branch("all_tracks_per_bunch_crossing_truth_class", &m_all_tracks_per_bunch_crossing_truth_class);
  m_truth_tree->Branch("SVF_primary_trackIDs", &m_SVF_primary_trackIDs);
  m_truth_tree->Branch("SVF_secondary_trackIDs", &m_SVF_secondary_trackIDs);
  m_truth_tree->Branch("SVF_primary_trackPIDs", &m_SVF_primary_trackPIDs);
  m_truth_tree->Branch("SVF_secondary_trackPIDs", &m_SVF_secondary_trackPIDs);
  m_truth_tree->Branch("SVF_track_truth_pT", &m_SVF_track_truth_pT);
  m_truth_tree->Branch("SVF_track_truth_eta", &m_SVF_track_truth_eta);
  m_truth_tree->Branch("SVF_track_truth_phi", &m_SVF_track_truth_phi);

  //--- Matched/unmatched SVF diagnostic arrays are separate per-vertex subsets.
  //--- Their coordinates and momenta are reconstructed quantities, not truth values;
  //--- the cluster counts are the numbers of keys in the retrieved seeds.
  m_truth_tree->Branch("SVF_unmatched_track_x", &m_SVF_unmatched_track_x);
  m_truth_tree->Branch("SVF_unmatched_track_y", &m_SVF_unmatched_track_y);
  m_truth_tree->Branch("SVF_unmatched_track_z", &m_SVF_unmatched_track_z);
  m_truth_tree->Branch("SVF_matched_track_x", &m_SVF_matched_track_x);
  m_truth_tree->Branch("SVF_matched_track_y", &m_SVF_matched_track_y);
  m_truth_tree->Branch("SVF_matched_track_z", &m_SVF_matched_track_z);
  m_truth_tree->Branch("SVF_unmatched_track_pT", &m_SVF_unmatched_track_pT);
  m_truth_tree->Branch("SVF_unmatched_track_eta", &m_SVF_unmatched_track_eta);
  m_truth_tree->Branch("SVF_unmatched_track_phi", &m_SVF_unmatched_track_phi);
  m_truth_tree->Branch("SVF_matched_track_pT", &m_SVF_matched_track_pT);
  m_truth_tree->Branch("SVF_matched_track_eta", &m_SVF_matched_track_eta);
  m_truth_tree->Branch("SVF_matched_track_phi", &m_SVF_matched_track_phi);
  m_truth_tree->Branch("SVF_unmatched_track_n_silicon_clusters", &m_SVF_unmatched_track_n_silicon_clusters);
  m_truth_tree->Branch("SVF_matched_track_n_silicon_clusters", &m_SVF_matched_track_n_silicon_clusters);
  m_truth_tree->Branch("SVF_unmatched_track_n_tpc_clusters", &m_SVF_unmatched_track_n_tpc_clusters);
  m_truth_tree->Branch("SVF_matched_track_n_tpc_clusters", &m_SVF_matched_track_n_tpc_clusters);
  //--- Matching-weight and embedding records are flattened over matched tracks in
  //--- vertex/track traversal order. In truth_weights and n_truth_particles_per_weight,
  //--- the outer index is a matched track, and the inner index enumerates weight bins.
  //--- Unlike the preceding diagnostic arrays, there is no outer vertex dimension.
  m_truth_tree->Branch("SVF_matched_track_max_truth_weight", &m_SVF_matched_track_max_truth_weight);
  m_truth_tree->Branch("SVF_matched_track_truth_weights", &m_SVF_matched_track_truth_weights);
  m_truth_tree->Branch("SVF_matched_track_n_truth_particles_per_weight", &m_SVF_matched_track_n_truth_particles_per_weight);
  m_truth_tree->Branch("SVF_matched_track_embed_ID", &m_SVF_matched_track_embed_ID);

  //--- Configuration snapshot supplied by the caller. DCA/beam/outlier distances
  //--- retain cm and TrackPtCut retains GeV. ChiCut belongs to the optional CPV
  //--- calculation. These stored values do not enforce analysis cuts in PV.
  m_SVF_cfg_tree->Branch("DcaCut", &m_SVF_cfg_DcaCut);
  m_SVF_cfg_tree->Branch("TrackPtCut", &m_SVF_cfg_TrackPtCut);
  m_SVF_cfg_tree->Branch("BeamLineCut", &m_SVF_cfg_BeamLineCut);
  m_SVF_cfg_tree->Branch("TrackQualityCut", &m_SVF_cfg_TrackQualityCut);
  m_SVF_cfg_tree->Branch("NmvtxRequired", &m_SVF_cfg_NmvtxRequired);
  m_SVF_cfg_tree->Branch("RequireINTT", &m_SVF_cfg_RequireINTT);
  m_SVF_cfg_tree->Branch("NinttRequired", &m_SVF_cfg_NinttRequired);
  m_SVF_cfg_tree->Branch("OutlierPairCut", &m_SVF_cfg_OutlierPairCut);
  m_SVF_cfg_tree->Branch("ChiCut", &m_ChiCut);
  m_SVF_cfg_tree->Branch("VtxConfigLabel", &m_VtxConfigLabel);

  //--- Persist the single configuration record immediately during initialization.
  m_SVF_cfg_tree->Fill();

  m_SVF_cfg_tree->Write(); 

  return Fun4AllReturnCodes::EVENT_OK;
}

int PV::InitRun(PHCompositeNode * /*topNode*/)
{
  std::cout << "PV::InitRun(PHCompositeNode *topNode) Initializing for Run XXX" << std::endl;
  return Fun4AllReturnCodes::EVENT_OK;
}

//--- Build crossing and vertex records for the current event.
//--- The processing order is reset, input/truth lookup, crossing inventory and
//--- optional CPV(BC), SVF inspection and optional CPV(SVF), then tree filling.
//--- All supplied non-null SVF vertices are inspected; largest-vertex selection,
//--- vertex-z acceptance and multiplicity cuts are left to downstream analysis.
int PV::process_event(PHCompositeNode *topNode)
{

  //--- Event controls and reset. CPV is disabled unless explicitly requested.
  auto* rc_cpv = recoConsts::instance();
  const bool run_ConstructPrimaryVertex =
  rc_cpv->FlagExist("RUN_CONSTRUCT_PRIMARY_VERTEX") &&
  rc_cpv->get_IntFlag("RUN_CONSTRUCT_PRIMARY_VERTEX") != 0;

  //--- Clear every per-event branch buffer here. 
  m_event_bunch_crossings.clear();
  m_tracks_per_bunch_crossing.clear();
  m_all_tracks_per_bunch_crossing_pT.clear();
  m_all_tracks_per_bunch_crossing_eta.clear();
  m_all_tracks_per_bunch_crossing_phi.clear();
  m_trackIDs_per_bunch_crossing.clear();
  m_n_vertices = 0;
  m_SVF_BC.clear();
  m_SVF_vertex_x.clear(); 
  m_SVF_vertex_y.clear(); 
  m_SVF_vertex_z.clear(); 
  m_SVF_vertex_x_error.clear();
  m_SVF_vertex_y_error.clear();
  m_SVF_vertex_z_error.clear();  
  m_SVF_trackIDs.clear();
  m_SVF_track_pT.clear();
  m_SVF_track_eta.clear();
  m_SVF_track_phi.clear(); 
  m_SVF_vertex_chisq.clear();
  m_SVF_vertex_ndof.clear();
  m_SVF_vertex_ACTS_DCA_t.clear();
  m_SVF_vertex_ACTS_DCA_t_error.clear();
  m_SVF_vertex_ACTS_DCA_l.clear();
  m_SVF_vertex_ACTS_DCA_l_error.clear();

  m_CPV_SVF_BC.clear();
  m_CPV_SVF_vertex_x.clear();
  m_CPV_SVF_vertex_y.clear();
  m_CPV_SVF_vertex_z.clear();
  m_CPV_SVF_track_pT.clear();
  m_CPV_SVF_track_eta.clear();
  m_CPV_SVF_track_phi.clear();
  m_CPV_SVF_vertex_chisq.clear();
  m_CPV_SVF_vertex_ndof.clear();
  m_CPV_SVF_n_vertex_contributors.clear();
  m_CPV_SVF_difference_contributors_true_vtxFlags.clear();
  m_CPV_SVF_vertex_KFP_DCA_t.clear();
  m_CPV_SVF_vertex_KFP_DCA_t_error.clear();

  m_CPV_BC.clear();
  m_CPV_BC_vertex_x.clear();
  m_CPV_BC_vertex_y.clear();
  m_CPV_BC_vertex_z.clear();
  m_CPV_BC_track_pT.clear();
  m_CPV_BC_track_eta.clear();
  m_CPV_BC_track_phi.clear();
  m_CPV_BC_vertex_chisq.clear();
  m_CPV_BC_vertex_ndof.clear();
  m_CPV_BC_n_vertex_contributors.clear();
  m_CPV_BC_difference_contributors_true_vtxFlags.clear();
  m_CPV_BC_vertex_KFP_DCA_t.clear();
  m_CPV_BC_vertex_KFP_DCA_t_error.clear();

  m_SVF_execution_time_ms.clear();
  m_CPV_SVF_execution_time_ms.clear();
  m_CPV_BC_execution_time_ms.clear();

  m_truth_primary_vertex_id.clear();
  m_truth_vertex_BC.clear();
  m_truth_vertex_embed_id.clear();
  m_truth_vertex_x.clear();
  m_truth_vertex_y.clear();
  m_truth_vertex_z.clear();
  m_truth_vertex_t.clear();

  m_n_total_SVF_tracks.clear();
  m_n_total_SVF_tracks_primary_matched.clear();
  m_n_total_SVF_tracks_secondary_matched.clear();
  m_n_total_SVF_tracks_unmatched.clear();
  m_n_total_BC_tracks.clear();
  m_n_total_BC_tracks_primary_matched.clear();
  m_n_total_BC_tracks_secondary_matched.clear();
  m_n_total_BC_tracks_unmatched.clear();

  m_all_tracks_per_bunch_crossing_truth_pT.clear();
  m_all_tracks_per_bunch_crossing_truth_eta.clear();
  m_all_tracks_per_bunch_crossing_truth_phi.clear();
  m_all_tracks_per_bunch_crossing_truth_class.clear();
  m_SVF_primary_trackIDs.clear();
  m_SVF_secondary_trackIDs.clear();
  m_SVF_primary_trackPIDs.clear();
  m_SVF_secondary_trackPIDs.clear();
  m_SVF_track_truth_pT.clear();
  m_SVF_track_truth_eta.clear();
  m_SVF_track_truth_phi.clear();

  m_SVF_unmatched_track_x.clear();
  m_SVF_unmatched_track_y.clear();
  m_SVF_unmatched_track_z.clear();
  m_SVF_matched_track_x.clear();
  m_SVF_matched_track_y.clear();
  m_SVF_matched_track_z.clear();
  m_SVF_unmatched_track_pT.clear();
  m_SVF_unmatched_track_eta.clear();
  m_SVF_unmatched_track_phi.clear();
  m_SVF_matched_track_pT.clear();
  m_SVF_matched_track_eta.clear();
  m_SVF_matched_track_phi.clear();
  m_SVF_unmatched_track_n_silicon_clusters.clear();
  m_SVF_matched_track_n_silicon_clusters.clear();
  m_SVF_unmatched_track_n_tpc_clusters.clear();
  m_SVF_matched_track_n_tpc_clusters.clear();
  m_SVF_matched_track_max_truth_weight.clear();
  m_SVF_matched_track_truth_weights.clear();
  m_SVF_matched_track_n_truth_particles_per_weight.clear();
  m_SVF_matched_track_embed_ID.clear();

  recoConsts* rc_timing = recoConsts::instance();
  if (rc_timing->FlagExist("SVF_EXECUTION_TIME_MS"))
  {
  m_SVF_execution_time_ms.push_back(rc_timing->get_FloatFlag("SVF_EXECUTION_TIME_MS"));
  }
  else
  {
  m_SVF_execution_time_ms.push_back(-1.0F);
  }

  //--- Optional truth inputs. Missing either truth node disables truth-dependent
  //--- calculations, independently of the output-mode flag.
  auto truthinfo = findNode::getClass<PHG4TruthInfoContainer>(topNode, "G4TruthInfo");
  //truthinfo->identify();

  auto reco_truth_map = findNode::getClass<SvtxPHG4ParticleMap>(topNode, "SvtxPHG4ParticleMap");
  //reco_truth_map->identify();

  const bool truth_flag = (truthinfo && reco_truth_map);

  //--- Stage primary truth vertices before the reconstructed crossing inventory
  //--- is known. Only matching crossing keys are serialized later.
  struct TruthVertexRecord
  {
    int id;
    int bunch_crossing;
    int embed_id;
    float x;
    float y;
    float z;
    float t;
  };
  std::vector<TruthVertexRecord> truth_vertex_records; 

  if (!truth_flag){ std::cout << "No truth info (DATA mode)" << std::endl; }
 
  if (truth_flag)
  { 
  auto prim_vtx_range = truthinfo->GetPrimaryVtxRange();

  int n_prim_vtx = 0;

  for (auto it = prim_vtx_range.first; it != prim_vtx_range.second; ++it)
  {
    
    const int point_id = it->first;
    const PHG4VtxPoint* prim_vtx = it->second;
    (void) prim_vtx; 

    //--- Derive the crossing by rounding time / crossing interval. Non-finite time
    //--- gets an integer sentinel and is excluded from serialized truth vertices.
    const float truth_vertex_t = prim_vtx->get_t(); 
    const int truth_crossing = std::isfinite(prim_vtx->get_t()) ? 
    static_cast<int>(std::round(prim_vtx->get_t() / sphenix_constants::time_between_crossings)) : std::numeric_limits<int>::max();
    const int embed_id = truthinfo->isEmbededVtx(point_id);

    float truth_vertex_x = prim_vtx->get_x();
    float truth_vertex_y = prim_vtx->get_y();
    float truth_vertex_z = prim_vtx->get_z();

    std::cout << "Truth Primary Vertex: " << n_prim_vtx
	            << " id = " << point_id
	            << " truth BC=" << truth_crossing
              << " embed id =" << embed_id
              << " x=" << truth_vertex_x
              << " y=" << truth_vertex_y
              << " z=" << truth_vertex_z
              << " t=" << truth_vertex_t
              << std::endl;
    
    ++n_prim_vtx;

    truth_vertex_records.push_back(
    {
      point_id,
      truth_crossing,
      embed_id,
      truth_vertex_x,
      truth_vertex_y,
      truth_vertex_z,
      truth_vertex_t
    });

  }

  if (n_prim_vtx == 0){ std::cout << "No primary truth vertices found" << std::endl; }

  auto prim_track_range = truthinfo->GetPrimaryParticleRange();
  auto sec_track_range  = truthinfo->GetSecondaryParticleRange();

  int n_primary_tracks = 0;
  for (auto it = prim_track_range.first; it != prim_track_range.second; ++it)
  {
    ++n_primary_tracks;
  }

  int n_secondary_tracks = 0;
  for (auto it = sec_track_range.first; it != sec_track_range.second; ++it)
  {
    ++n_secondary_tracks;
  }

  }
 
  //--- Required reconstructed inputs. Missing maps abort the event; the node
  //--- objects remain owned by Fun4All. 
  auto vertexmap = findNode::getClass<SvtxVertexMap>(topNode, "SvtxVertexMap");
  if (!vertexmap)
  {
    std::cout << "Error: Could not find SvtxVertexMap node!" << std::endl;
    return Fun4AllReturnCodes::ABORTEVENT;
  }

  vertexmap->identify(); 
  
  auto trackmap = findNode::getClass<SvtxTrackMap>(topNode, "SvtxTrackMap");
  if (!trackmap)
  {
    std::cout << "Error: Could not find SvtxTrackMap node!" << std::endl;
    return Fun4AllReturnCodes::ABORTEVENT;
  }

  trackmap->identify();

  //--- Seed containers support input track versions that store seed IDs rather
  //--- than direct pointers. Individual missing seeds are handled in the track loops.
  auto* silicon_seed_map = findNode::getClass<TrackSeedContainer>(topNode, "SiliconTrackSeedContainer");
  auto* tpc_seed_map = findNode::getClass<TrackSeedContainer>(topNode, "TpcTrackSeedContainer");

  m_n_vertices = vertexmap->size(); 

  //--- Temporary event-summary records. Each method has its own crossing-keyed map;
  //--- these are not additional ROOT branches or persistent vertex-map nodes.
  struct VertexInfo {
      float x, y, z, chi2;
      int ndof;
      int ncontr;
  };

  std::map<int, std::vector<VertexInfo>> svf_by_bc;
  std::map<int, std::vector<VertexInfo>> cpv_svf_by_bc;
  std::map<int, std::vector<VertexInfo>> cpv_bc_by_bc;

  //--- Build the silicon-seeded crossing inventory and optional CPV(BC) input.
  struct KFTrackInfo {
    KFParticle particle;
    int bc;
    unsigned int trackid;
  };

  std::map<int, std::vector<KFTrackInfo>> tracks_by_bc;
  std::map<int, std::vector<unsigned int>> trackIDs_by_bc;
  std::map<int, std::vector<int>> track_truth_class_by_bc;
  std::map<int, std::vector<float>> track_pT_by_bc;
  std::map<int, std::vector<float>> track_eta_by_bc;
  std::map<int, std::vector<float>> track_phi_by_bc;
  std::map<int, std::vector<float>> track_truth_pT_by_bc;
  std::map<int, std::vector<float>> track_truth_eta_by_bc;
  std::map<int, std::vector<float>> track_truth_phi_by_bc;

  int total_tracks_per_event = trackmap->size();

  for (auto trackIter = trackmap->begin(); trackIter != trackmap->end(); ++trackIter)
  {
      SvtxTrack* track = trackIter->second;
      if (!track) continue;

      //--- Retain only tracks with a resolvable silicon seed: pointer first, then ID.
      //--- This checks seed presence, not an explicit MVTX/INTT cluster-count threshold.
      auto* silicon_seed = track->get_silicon_seed();
      if (!silicon_seed && silicon_seed_map)
      {
      const auto seed_id = track->get_silicon_seed_id();
      if (seed_id != std::numeric_limits<unsigned short>::max())
      {
      silicon_seed = silicon_seed_map->get(seed_id);
      }
      }
      if (!silicon_seed) continue;

      int bc = track->get_crossing();
      
      trackIDs_by_bc[bc].push_back(track->get_id());

      float pT = track->get_pt();
      float eta = track->get_eta();
      float phi = track->get_phi();
      track_pT_by_bc[bc].push_back(pT);
      track_eta_by_bc[bc].push_back(eta);
      track_phi_by_bc[bc].push_back(phi);

      //--- Resolve the largest-weight truth association. If several IDs share that
      //--- weight, rbegin() chooses the largest ID. An unresolved particle is unmatched.
      if (truth_flag)
      { 
      PHG4Particle* p = nullptr;
      auto truth_set = reco_truth_map->get(track->get_id());
      if (!truth_set.empty())
      {
        auto best = *truth_set.rbegin();
        int tid = *best.second.rbegin();
        p = truthinfo->GetParticle(tid);
      }

      //--- Crossing truth records use a class code plus -999 kinematic placeholders
      //--- to retain alignment with reconstructed crossing tracks.
      int truth_class = 0;  //--- 0 = no resolved truth particle

      if (p)
      {
	      float px = p->get_px();
        float py = p->get_py();
        float pz = p->get_pz();

        TVector3 v(px, py, pz);
        float BC_track_truth_pT = v.Pt();
        float BC_track_truth_eta = v.Eta();
        float BC_track_truth_phi = v.Phi();

        track_truth_pT_by_bc[bc].push_back(BC_track_truth_pT);
        track_truth_eta_by_bc[bc].push_back(BC_track_truth_eta);
        track_truth_phi_by_bc[bc].push_back(BC_track_truth_phi);

    	if (truthinfo->is_sPHENIX_primary(p)) {truth_class = 1;}
    	else {truth_class = 2;}
      }
     
      if (!p)
      {
	      track_truth_pT_by_bc[bc].push_back(-999.0);
        track_truth_eta_by_bc[bc].push_back(-999.0);
        track_truth_phi_by_bc[bc].push_back(-999.0);

	    truth_class = 0;  
      }

      track_truth_class_by_bc[bc].push_back(truth_class);
      
      }

      //--- Create a placeholder even with CPV disabled: crossing bookkeeping still
      //--- uses KFTrackInfo, but only the enabled path populates/uses its KFParticle.
      KFParticle kfp_particle;

      if (run_ConstructPrimaryVertex) {
      float params[6] = {
        track->get_x(),
        track->get_y(),
        track->get_z(),
        track->get_px(),
        track->get_py(),
        track->get_pz()
      };

      //--- Pack the lower triangle of the 6x6 covariance in (x,y,z,px,py,pz) order
      //--- into the 21-element representation passed to KFParticle.
      float cov[21];
      unsigned int idx = 0;
      for (unsigned int i = 0; i < 6; ++i)
      {
          for (unsigned int j = 0; j <= i; ++j)
          {
              cov[idx] = track->get_error(i, j);
              idx++;
          }
      }

      int charge = track->get_charge();
      kfp_particle.Create(params, cov, charge, -1);
      kfp_particle.NDF() = track->get_ndf();
      kfp_particle.Chi2() = track->get_chisq();
      kfp_particle.SetId(track->get_id());
      }

      //--- Always record crossing membership, including when CPV is disabled.
      tracks_by_bc[bc].push_back({kfp_particle, bc, track->get_id()});
  }

  //--- Store truth vertices only for crossings containing retained reconstructed
  //--- tracks. A crossing need not have a reconstructed vertex to satisfy this test.
  const int invalid_truth_crossing = std::numeric_limits<int>::max(); //--- Sentinel for non-finite truth time

  for (const auto& truth_vertex : truth_vertex_records)
  {
    if (truth_vertex.bunch_crossing == invalid_truth_crossing){ continue;}

    const auto reconstructed_bc = tracks_by_bc.find(truth_vertex.bunch_crossing);

    if (reconstructed_bc == tracks_by_bc.end()){ continue;}

    m_truth_primary_vertex_id.push_back(truth_vertex.id);
    m_truth_vertex_BC.push_back(truth_vertex.bunch_crossing);
    m_truth_vertex_embed_id.push_back(truth_vertex.embed_id);
    m_truth_vertex_x.push_back(truth_vertex.x);
    m_truth_vertex_y.push_back(truth_vertex.y);
    m_truth_vertex_z.push_back(truth_vertex.z);
    m_truth_vertex_t.push_back(truth_vertex.t);
  }

  //--- Serialize crossing maps in their common ascending-key order. In truth-enabled
  //--- events the truth arrays use the same crossing/track layout; otherwise they
  //--- remain empty. Each reco track with no resolved truth match has a placeholder.
  for (const auto& entry : trackIDs_by_bc)
  {
      m_trackIDs_per_bunch_crossing.push_back(entry.second);
  } 

  for (const auto& entry : track_pT_by_bc)
  {
      m_all_tracks_per_bunch_crossing_pT.push_back(entry.second);
  }
  for (const auto& entry : track_eta_by_bc)
  {
      m_all_tracks_per_bunch_crossing_eta.push_back(entry.second);
  }
  for (const auto& entry : track_phi_by_bc)
  {
      m_all_tracks_per_bunch_crossing_phi.push_back(entry.second);
  }

  for (const auto& entry : track_truth_pT_by_bc)
  {
      m_all_tracks_per_bunch_crossing_truth_pT.push_back(entry.second);
  }
  for (const auto& entry : track_truth_eta_by_bc)
  {
      m_all_tracks_per_bunch_crossing_truth_eta.push_back(entry.second);
  }
  for (const auto& entry : track_truth_phi_by_bc)
  {
      m_all_tracks_per_bunch_crossing_truth_phi.push_back(entry.second);
  }

  for (const auto& entry : track_truth_class_by_bc)
  {
      m_all_tracks_per_bunch_crossing_truth_class.push_back(entry.second);
  }

  if (tracks_by_bc.empty())
  {
    std::cout << "No reconstructed tracks with silicon hits were found in this event" << std::endl;
    std::cout << "TPC-only tracks are excluded from the analysis but can exist in SvtxTrackMap " << std::endl;
  }
 
  //--- Empty-event CPV sentinel: crossing and positions/chi2 are -1; NDF and
  //--- contributors are zero. No CPV track-array or timing entry is added here.
  if (run_ConstructPrimaryVertex && tracks_by_bc.empty())
  {
    m_CPV_BC.push_back(-1);
    m_CPV_BC_vertex_x.push_back(-1);
    m_CPV_BC_vertex_y.push_back(-1);
    m_CPV_BC_vertex_z.push_back(-1);
    m_CPV_BC_vertex_chisq.push_back(-1);
    m_CPV_BC_vertex_ndof.push_back(0);
    m_CPV_BC_n_vertex_contributors.push_back(0);
  }

  //--- Per-crossing summaries and optional CPV reconstruction. Crossing and truth
  //--- bookkeeping runs regardless of whether ConstructPrimaryVertex is enabled.
  for (auto& bc_entry : tracks_by_bc)
  {
      int bc = bc_entry.first;      
      std::vector<KFTrackInfo>& bc_tracks = bc_entry.second;
      int number_of_tracks_per_bunch_crossing = bc_entry.second.size();

      m_event_bunch_crossings.push_back(bc);
      m_tracks_per_bunch_crossing.push_back(number_of_tracks_per_bunch_crossing);

      if (truth_flag)
      {
      int n_total_BC_tracks = 0;
      int n_total_BC_tracks_primary_matched = 0;
      int n_total_BC_tracks_secondary_matched = 0;
      int n_total_BC_tracks_unmatched = 0;

      for (const auto& bc_track_info : bc_tracks)
	    {
 	    PHG4Particle* p = nullptr;
	    auto truth_set = reco_truth_map->get(bc_track_info.trackid);
  	  if (!truth_set.empty())
          {
            auto best = *truth_set.rbegin();
            int tid = *best.second.rbegin();
            p = truthinfo->GetParticle(tid);
          }	  
	  
	    ++n_total_BC_tracks;

	    if (!p){++n_total_BC_tracks_unmatched;}
      else if (truthinfo->is_sPHENIX_primary(p)){++n_total_BC_tracks_primary_matched;}
      else{++n_total_BC_tracks_secondary_matched;} 
	    }

	    m_n_total_BC_tracks.push_back(n_total_BC_tracks);
      m_n_total_BC_tracks_primary_matched.push_back(n_total_BC_tracks_primary_matched);
      m_n_total_BC_tracks_secondary_matched.push_back(n_total_BC_tracks_secondary_matched);
      m_n_total_BC_tracks_unmatched.push_back(n_total_BC_tracks_unmatched);

      }

      if (run_ConstructPrimaryVertex) {
      //--- CPV(BC) consumes all retained silicon-seeded tracks in this crossing, without
      //--- reapplying the configured SVF quality, pT or pairwise-DCA cuts.
      const unsigned int bc_size = bc_entry.second.size(); 

      const KFParticle* bc_kfparticles[bc_size];
      for (unsigned int i = 0; i < bc_size; i++)
      {
          bc_kfparticles[i] = &bc_tracks[i].particle;
      }

      bool bc_vtxFlags[bc_size]; 
      KFVertex bc_vertex;

      const auto CPV_BC_start_time = std::chrono::steady_clock::now();

      //--- Use m_ChiCut from setChiCut() (default defined in PV.h). The timer brackets
      //--- only this reconstruction call, excluding conversion and DCA calculations.
      bc_vertex.ConstructPrimaryVertex(bc_kfparticles, bc_size, bc_vtxFlags, m_ChiCut);

      const auto CPV_BC_stop_time = std::chrono::steady_clock::now();

      const float CPV_BC_execution_time_ms = 
      std::chrono::duration<float, std::milli>(CPV_BC_stop_time - CPV_BC_start_time).count();

      m_CPV_BC_execution_time_ms.push_back(CPV_BC_execution_time_ms);

      //--- Convert the fitted vertex for GetDistanceFromVertexXY. Only final-flagged
      //--- tracks enter the CPV kinematic/DCA arrays; these arrays are not a copy of
      //--- the complete crossing inventory.
      KFParticle kfp_vertex(bc_vertex);

      std::vector<float> thisCPVBCVertexTrackPts; 
      std::vector<float> thisCPVBCVertexTrackEta;
      std::vector<float> thisCPVBCVertexTrackPhi;
      std::vector<float> thisCPVBCVertexTrackDCAs;
      std::vector<float> thisCPVBCVertexTrackDCAErrors;

      for (size_t i = 0; i < bc_tracks.size(); ++i)
      {
        //--- Final CPV selection. No additional contributor-count or minimum crossing
        //--- multiplicity requirement is applied to these stored track observables.
        if (!bc_vtxFlags[i]) continue;

        float pt = bc_tracks[i].particle.GetPt();
        thisCPVBCVertexTrackPts.push_back(pt);
        float eta = bc_tracks[i].particle.GetEta();
        thisCPVBCVertexTrackEta.push_back(eta);
        float phi = bc_tracks[i].particle.GetPhi();
        thisCPVBCVertexTrackPhi.push_back(phi);

        float dca_xy     = std::numeric_limits<float>::quiet_NaN();
        float dca_xy_err = std::numeric_limits<float>::quiet_NaN();

        bc_tracks[i].particle.GetDistanceFromVertexXY(
          kfp_vertex,
          dca_xy,
          dca_xy_err
        );

        thisCPVBCVertexTrackDCAs.push_back(dca_xy);
        thisCPVBCVertexTrackDCAErrors.push_back(dca_xy_err);

      }

      m_CPV_BC_track_pT.push_back(thisCPVBCVertexTrackPts);
      m_CPV_BC_track_eta.push_back(thisCPVBCVertexTrackEta);
      m_CPV_BC_track_phi.push_back(thisCPVBCVertexTrackPhi);
      m_CPV_BC_vertex_KFP_DCA_t.push_back(thisCPVBCVertexTrackDCAs);
      m_CPV_BC_vertex_KFP_DCA_t_error.push_back(thisCPVBCVertexTrackDCAErrors);

      //--- Record GetNContributors() and its difference from the count of true final
      //--- flags separately; do not assume the two counts describe identical subsets.
      int nTrueFlags = 0;
      for (unsigned int i = 0; i < bc_size; ++i)
      {
        if (bc_vtxFlags[i])
          ++nTrueFlags;
      }
 
      int CPV_BC 	              		     	             = bc;
      float CPV_BC_vertex_x       	     	             = bc_vertex.GetX();
      float CPV_BC_vertex_y       	     	             = bc_vertex.GetY();
      float CPV_BC_vertex_z       	     	             = bc_vertex.GetZ();
      float CPV_BC_vertex_chisq     	     	           = bc_vertex.GetChi2();
      int CPV_BC_vertex_ndof      	     	             = bc_vertex.GetNDF();
      int CPV_BC_n_vertex_contributors        	       = bc_vertex.GetNContributors();
      int CPV_BC_difference_contributors_true_vtxFlags = CPV_BC_n_vertex_contributors - nTrueFlags;

      m_CPV_BC.push_back(CPV_BC);
      m_CPV_BC_vertex_x.push_back(CPV_BC_vertex_x);
      m_CPV_BC_vertex_y.push_back(CPV_BC_vertex_y);
      m_CPV_BC_vertex_z.push_back(CPV_BC_vertex_z);
      m_CPV_BC_vertex_chisq.push_back(CPV_BC_vertex_chisq);
      m_CPV_BC_vertex_ndof.push_back(CPV_BC_vertex_ndof);
      m_CPV_BC_n_vertex_contributors.push_back(CPV_BC_n_vertex_contributors);
      m_CPV_BC_difference_contributors_true_vtxFlags.push_back(CPV_BC_difference_contributors_true_vtxFlags);

      cpv_bc_by_bc[bc].push_back({  
       CPV_BC_vertex_x,
       CPV_BC_vertex_y,
       CPV_BC_vertex_z,
       CPV_BC_vertex_chisq,
       CPV_BC_vertex_ndof,
       CPV_BC_n_vertex_contributors
      });

      }
  }

  //--- Inspect all supplied SVF vertices and optionally refit their retained
  //--- associated tracks with CPV. No largest-vertex or vertex-z selection is made.
  for (SvtxVertexMap::ConstIter iter = vertexmap->begin(); iter != vertexmap->end(); ++iter)
  {

    SvtxVertex *vertex = iter->second;
    if (!vertex) continue;

    //--- Copy the input vertex parameters. Position errors are square roots of the
    //--- covariance diagonal; values are not rescaled or otherwise repaired here.
    float SVF_vertex_x = vertex->get_x();
    float SVF_vertex_y = vertex->get_y();
    float SVF_vertex_z = vertex->get_z();
    float SVF_vertex_chisq = vertex->get_chisq();
    unsigned int SVF_vertex_ndof = vertex->get_ndof();
    float SVF_vertex_x_error = std::sqrt(vertex->get_error(0,0)); 
    float SVF_vertex_y_error = std::sqrt(vertex->get_error(1,1));
    float SVF_vertex_z_error = std::sqrt(vertex->get_error(2,2));

    m_SVF_vertex_x.push_back(SVF_vertex_x); 
    m_SVF_vertex_y.push_back(SVF_vertex_y); 
    m_SVF_vertex_z.push_back(SVF_vertex_z);
    m_SVF_vertex_chisq.push_back(SVF_vertex_chisq);
    m_SVF_vertex_ndof.push_back(SVF_vertex_ndof);
    m_SVF_vertex_x_error.push_back(SVF_vertex_x_error);
    m_SVF_vertex_y_error.push_back(SVF_vertex_y_error);
    m_SVF_vertex_z_error.push_back(SVF_vertex_z_error);
    //vertex->identify();
   
    //--- Infer the vertex crossing from the first retained associated track. Mixed
    //--- crossings produce a warning, not a rejection. With no retained track, the
    //--- initialized vertex_bc value of zero is stored.
    bool have_vertex_bc = false;
    int vertex_bc = 0;

    std::vector<unsigned int> thisVertexTracks;
    std::vector<unsigned int> thisVertexPrimaryTracks;
    std::vector<unsigned int> thisVertexSecondaryTracks;
    std::vector<int> thisVertexPrimaryTrackPIDs;
    std::vector<int> thisVertexSecondaryTrackPIDs;
    std::vector<float> thisSVFVertexTrackPts;
    std::vector<float> thisSVFVertexTrackEta;
    std::vector<float> thisSVFVertexTrackPhi;
    
    std::vector<float> thisSVFVertexTrackTruthPts;
    std::vector<float> thisSVFVertexTrackTruthEta;
    std::vector<float> thisSVFVertexTrackTruthPhi;    
   
    std::vector<float> thisSVFVertexUnmatchedTrackX;
    std::vector<float> thisSVFVertexUnmatchedTrackY;
    std::vector<float> thisSVFVertexUnmatchedTrackZ;
    std::vector<float> thisSVFVertexMatchedTrackX;
    std::vector<float> thisSVFVertexMatchedTrackY;
    std::vector<float> thisSVFVertexMatchedTrackZ;

    std::vector<float> thisSVFVertexUnmatchedTrackPts;
    std::vector<float> thisSVFVertexUnmatchedTrackEta;
    std::vector<float> thisSVFVertexUnmatchedTrackPhi;
    std::vector<float> thisSVFVertexMatchedTrackPts;
    std::vector<float> thisSVFVertexMatchedTrackEta;
    std::vector<float> thisSVFVertexMatchedTrackPhi;

    std::vector<unsigned int> thisSVFVertexUnmatchedTrackNSiliconClusters;
    std::vector<unsigned int> thisSVFVertexMatchedTrackNSiliconClusters;

    std::vector<unsigned int> thisSVFVertexUnmatchedTrackNTPCClusters;
    std::vector<unsigned int> thisSVFVertexMatchedTrackNTPCClusters;

    std::vector<float> thisSVFVertexTrackTransverseDCAs;
    std::vector<float> thisSVFVertexTrackTransverseDCAErrors; 
    std::vector<float> thisSVFVertexTrackLongitudinalDCAs;
    std::vector<float> thisSVFVertexTrackLongitudinalDCAErrors;

    //--- KFParticle conversions are appended only when the CPV path is enabled.
    std::vector<KFParticle> myParticles;
 
    int n_total_SVF_tracks = 0;
    int n_total_SVF_tracks_primary_matched = 0;
    int n_total_SVF_tracks_secondary_matched = 0;
    int n_total_SVF_tracks_unmatched = 0;
  
    //--- Retain only retrievable, silicon-seeded associated tracks. This module does
    //--- not repeat upstream SVF pT, quality, beam-spot or pairwise-DCA selections.
    for (auto trKiter = vertex->begin_tracks(); trKiter != vertex->end_tracks(); ++trKiter) 
    {
   
      unsigned int trackid = *trKiter;

      SvtxTrack* track = trackmap->get(trackid);
      if (!track) continue;

      auto* silicon_seed = track->get_silicon_seed();
      if (!silicon_seed && silicon_seed_map)
      { 
      const auto seed_id = track->get_silicon_seed_id();
      if (seed_id != std::numeric_limits<unsigned short>::max())
      {
      silicon_seed = silicon_seed_map->get(seed_id);
      }
      }
      if (!silicon_seed) continue;

      thisVertexTracks.push_back(trackid);
      
      //--- Count cluster keys using pointer/ID-compatible seeds. A missing TPC seed
      //--- produces a zero TPC-cluster count, not a rejection of the associated track.
      unsigned int n_silicon_clus = silicon_seed->size_cluster_keys();
      auto* tpc_seed = track->get_tpc_seed();
      if (!tpc_seed && tpc_seed_map)
      {
      const auto seed_id = track->get_tpc_seed_id();
      if (seed_id != std::numeric_limits<unsigned short>::max())
      {
      tpc_seed = tpc_seed_map->get(seed_id);
      }
      }
      unsigned int n_tpc_clus = 0;
      if (tpc_seed)
      {
      n_tpc_clus = tpc_seed->size_cluster_keys();
      }

      //--- Keep the first retained track crossing as the vertex label.
      if (!have_vertex_bc){
       vertex_bc = track->get_crossing();
       have_vertex_bc = true;
      }
      else if (track->get_crossing() != vertex_bc)
      {
       std::cout << "Warning: Mixed Bunch Crossings in SVF vertex" << std::endl;
      }

      float pt = track->get_pt();
      thisSVFVertexTrackPts.push_back(pt);
      float eta = track->get_eta();
      thisSVFVertexTrackEta.push_back(eta);
      float phi = track->get_phi();
      thisSVFVertexTrackPhi.push_back(phi);

      if (truth_flag)
      {
      PHG4Particle *particle = nullptr;
      //--- The association map is ordered by weight. Choose the largest weight and,
      //--- within its ID set, the largest ID. A missing particle remains unmatched;
      //--- unmatched does not by itself establish a physical fake-track classification.
      std::map<float, std::set<int>> truth_set = reco_truth_map->get(track->get_id());
      float max_truth_weight = -1.0;
      std::vector<float> truth_weights;
      std::vector<int> n_truth_particles_per_weight;
      if (!truth_set.empty())
      {
	    for (const auto& entry : truth_set)
      {  
      truth_weights.push_back(entry.first);
      n_truth_particles_per_weight.push_back(entry.second.size());
      } 
      std::pair<float, std::set<int>> best_weight = *truth_set.rbegin();
	    max_truth_weight = best_weight.first;
      int best_truth_id = *best_weight.second.rbegin();
      particle = truthinfo->GetParticle(best_truth_id);
      }
 
      //--- Classify resolved particles with is_sPHENIX_primary(); all other resolved
      //--- particles enter the secondary category. Inactive alternatives are retained.
      bool is_primary = false;

      if (particle)
      {
	    is_primary = truthinfo->is_sPHENIX_primary(particle);

    	float px = particle->get_px();
      float py = particle->get_py();
      float pz = particle->get_pz();
      
	    TVector3 v(px, py, pz);
      float SVF_track_truth_pt = v.Pt();
	    float SVF_track_truth_eta = v.Eta();
      float SVF_track_truth_phi = v.Phi();
      
	    thisSVFVertexTrackTruthPts.push_back(SVF_track_truth_pt);
      thisSVFVertexTrackTruthEta.push_back(SVF_track_truth_eta);
	    thisSVFVertexTrackTruthPhi.push_back(SVF_track_truth_phi);

      thisSVFVertexMatchedTrackX.push_back(track->get_x());
      thisSVFVertexMatchedTrackY.push_back(track->get_y());
      thisSVFVertexMatchedTrackZ.push_back(track->get_z());

	    thisSVFVertexMatchedTrackPts.push_back(track->get_pt());
      thisSVFVertexMatchedTrackEta.push_back(track->get_eta());
      thisSVFVertexMatchedTrackPhi.push_back(track->get_phi());

	    thisSVFVertexMatchedTrackNSiliconClusters.push_back(n_silicon_clus);
	    thisSVFVertexMatchedTrackNTPCClusters.push_back(n_tpc_clus);

	    m_SVF_matched_track_max_truth_weight.push_back(max_truth_weight);
      m_SVF_matched_track_truth_weights.push_back(truth_weights);
      m_SVF_matched_track_n_truth_particles_per_weight.push_back(n_truth_particles_per_weight);	

	    int embed_id = truthinfo->isEmbeded(particle->get_track_id());
	    m_SVF_matched_track_embed_ID.push_back(embed_id);

      }
      
      ++n_total_SVF_tracks;

      //--- SVF truth kinematics have no unmatched placeholder. The dedicated unmatched
      //--- arrays instead store the reconstructed properties of these retained tracks.
      if (!particle)
      {
	    thisSVFVertexUnmatchedTrackX.push_back(track->get_x());
      thisSVFVertexUnmatchedTrackY.push_back(track->get_y());
      thisSVFVertexUnmatchedTrackZ.push_back(track->get_z());

	    thisSVFVertexUnmatchedTrackPts.push_back(track->get_pt());
      thisSVFVertexUnmatchedTrackEta.push_back(track->get_eta());
      thisSVFVertexUnmatchedTrackPhi.push_back(track->get_phi());

	    thisSVFVertexUnmatchedTrackNSiliconClusters.push_back(n_silicon_clus);
	    thisSVFVertexUnmatchedTrackNTPCClusters.push_back(n_tpc_clus);

	    ++n_total_SVF_tracks_unmatched;
      }
      else if (is_primary)
      {
	    ++n_total_SVF_tracks_primary_matched;
	    int particle_PID = particle->get_pid();
	    thisVertexPrimaryTracks.push_back(trackid);
	    thisVertexPrimaryTrackPIDs.push_back(particle_PID);
      }
      else if (!is_primary) 
      {
      ++n_total_SVF_tracks_secondary_matched;
	    int particle_PID = particle->get_pid();
	    thisVertexSecondaryTracks.push_back(trackid);
	    thisVertexSecondaryTrackPIDs.push_back(particle_PID);
      }

      }
 
      //--- Compute track-to-vertex DCA for every retained associated track, independent
      //--- of truth availability. TrackAnalysisUtils returns ((transverse DCA, error),
      //--- (longitudinal DCA, error)); store its values directly, including non-finite
      //--- results. These are not pairwise DCAs or leave-one-out residuals. The input
      //--- track state depends on upstream propagation in the Fun4All macro.
      Acts::Vector3 vert(SVF_vertex_x, SVF_vertex_y, SVF_vertex_z);
      float dca_xy      = std::numeric_limits<float>::quiet_NaN();
      float dca_xy_err  = std::numeric_limits<float>::quiet_NaN();
      float dca_z       = std::numeric_limits<float>::quiet_NaN();
      float dca_z_err   = std::numeric_limits<float>::quiet_NaN();
      auto pair = TrackAnalysisUtils::get_dca(track, vert);
      dca_xy = pair.first.first;
      dca_xy_err = pair.first.second;
      dca_z = pair.second.first;
      dca_z_err = pair.second.second;
      thisSVFVertexTrackTransverseDCAs.push_back(dca_xy);
      thisSVFVertexTrackTransverseDCAErrors.push_back(dca_xy_err);
      thisSVFVertexTrackLongitudinalDCAs.push_back(dca_z);
      thisSVFVertexTrackLongitudinalDCAErrors.push_back(dca_z_err);

      if (run_ConstructPrimaryVertex) {
      KFParticle kfp_particle;

      float f_trackParameters[6] = {
          track->get_x(),
          track->get_y(),
          track->get_z(),
          track->get_px(),
          track->get_py(),
          track->get_pz()
      };
       
      //--- Pack the same lower-triangular 6x6 track covariance used in the CPV(BC) path.
      float f_trackCovariance[21];
      unsigned int idx = 0;
      for (unsigned int i = 0; i < 6; ++i)
      {
        for (unsigned int j = 0; j <= i; ++j)
        {
          f_trackCovariance[idx] = track->get_error(i, j);
          ++idx;
        }
      }

      int charge = track->get_charge();
      
      //--- Pass the track parameters, packed covariance, charge and existing -1 mass
      //--- argument to KFParticle::Create without introducing another mass hypothesis.
      kfp_particle.Create(f_trackParameters, f_trackCovariance, charge, -1);

      kfp_particle.NDF() = track->get_ndf();
      kfp_particle.Chi2() = track->get_chisq();
      kfp_particle.SetId(track->get_id());

      myParticles.push_back(kfp_particle);
      }

    }

    if (truth_flag)
    {

    m_n_total_SVF_tracks.push_back(n_total_SVF_tracks);
    m_n_total_SVF_tracks_primary_matched.push_back(n_total_SVF_tracks_primary_matched);
    m_n_total_SVF_tracks_secondary_matched.push_back(n_total_SVF_tracks_secondary_matched);
    m_n_total_SVF_tracks_unmatched.push_back(n_total_SVF_tracks_unmatched);
   
    m_SVF_primary_trackIDs.push_back(thisVertexPrimaryTracks);
    m_SVF_secondary_trackIDs.push_back(thisVertexSecondaryTracks);
    m_SVF_primary_trackPIDs.push_back(thisVertexPrimaryTrackPIDs);
    m_SVF_secondary_trackPIDs.push_back(thisVertexSecondaryTrackPIDs);

    m_SVF_track_truth_pT.push_back(thisSVFVertexTrackTruthPts);
    m_SVF_track_truth_eta.push_back(thisSVFVertexTrackTruthEta);
    m_SVF_track_truth_phi.push_back(thisSVFVertexTrackTruthPhi);

    m_SVF_unmatched_track_x.push_back(thisSVFVertexUnmatchedTrackX);
    m_SVF_unmatched_track_y.push_back(thisSVFVertexUnmatchedTrackY);
    m_SVF_unmatched_track_z.push_back(thisSVFVertexUnmatchedTrackZ);
    m_SVF_matched_track_x.push_back(thisSVFVertexMatchedTrackX);
    m_SVF_matched_track_y.push_back(thisSVFVertexMatchedTrackY);
    m_SVF_matched_track_z.push_back(thisSVFVertexMatchedTrackZ);
    m_SVF_unmatched_track_pT.push_back(thisSVFVertexUnmatchedTrackPts);
    m_SVF_unmatched_track_eta.push_back(thisSVFVertexUnmatchedTrackEta);
    m_SVF_unmatched_track_phi.push_back(thisSVFVertexUnmatchedTrackPhi);
    m_SVF_matched_track_pT.push_back(thisSVFVertexMatchedTrackPts);
    m_SVF_matched_track_eta.push_back(thisSVFVertexMatchedTrackEta);
    m_SVF_matched_track_phi.push_back(thisSVFVertexMatchedTrackPhi); 
    m_SVF_unmatched_track_n_silicon_clusters.push_back(thisSVFVertexUnmatchedTrackNSiliconClusters); 
    m_SVF_matched_track_n_silicon_clusters.push_back(thisSVFVertexMatchedTrackNSiliconClusters);
    m_SVF_unmatched_track_n_tpc_clusters.push_back(thisSVFVertexUnmatchedTrackNTPCClusters);
    m_SVF_matched_track_n_tpc_clusters.push_back(thisSVFVertexMatchedTrackNTPCClusters);

    }

    //--- Serialize the reconstructed per-vertex arrays regardless of truth or CPV
    //--- availability. Their common track ordering is established in the loop above.
    m_SVF_trackIDs.push_back(thisVertexTracks);
    m_SVF_track_pT.push_back(thisSVFVertexTrackPts);
    m_SVF_track_eta.push_back(thisSVFVertexTrackEta);
    m_SVF_track_phi.push_back(thisSVFVertexTrackPhi);
    m_SVF_vertex_ACTS_DCA_t.push_back(thisSVFVertexTrackTransverseDCAs);
    m_SVF_vertex_ACTS_DCA_t_error.push_back(thisSVFVertexTrackTransverseDCAErrors);
    m_SVF_vertex_ACTS_DCA_l.push_back(thisSVFVertexTrackLongitudinalDCAs);
    m_SVF_vertex_ACTS_DCA_l_error.push_back(thisSVFVertexTrackLongitudinalDCAErrors);

    //--- The event-summary maps are local to this call; SVF recording is independent
    //--- of whether either CPV comparison is enabled.
    m_SVF_BC.push_back(vertex_bc);
    svf_by_bc[vertex_bc].push_back({
    SVF_vertex_x,
    SVF_vertex_y,
    SVF_vertex_z,
    SVF_vertex_chisq,
    (int)SVF_vertex_ndof,
    (int)thisVertexTracks.size()
    });

    if (run_ConstructPrimaryVertex) {
    KFVertex myVertex;
   
    const unsigned int vertex_size = myParticles.size();
    const KFParticle* kfparticles[vertex_size];	  
    for (unsigned int i = 0; i < vertex_size; i++){kfparticles[i] =&myParticles[i];} 
    bool vtxFlags[vertex_size];
    
    const auto CPV_SVF_start_time = std::chrono::steady_clock::now();

    //--- CPV(SVF) refits the retained associated-track subset. m_ChiCut affects this
    //--- optional fit; it does not alter the supplied SVF vertex or its stored DCA.
    myVertex.ConstructPrimaryVertex(kfparticles,vertex_size,vtxFlags,m_ChiCut);

    const auto CPV_SVF_stop_time = std::chrono::steady_clock::now();

    const float CPV_SVF_execution_time_ms = 
    std::chrono::duration<float, std::milli>(CPV_SVF_stop_time - CPV_SVF_start_time).count();

    m_CPV_SVF_execution_time_ms.push_back(CPV_SVF_execution_time_ms);

    KFParticle kfp_vertex(myVertex);

    std::vector<float> thisCPVSVFVertexTrackPts;
    std::vector<float> thisCPVSVFVertexTrackEta;
    std::vector<float> thisCPVSVFVertexTrackPhi;
    std::vector<float> thisCPVSVFVertexTrackTransverseDCAs;
    std::vector<float> thisCPVSVFVertexTrackTransverseDCAErrors;    
    std::vector<float> thisCPVSVFVertexTrackLongitudinalDCAs;
    std::vector<float> thisCPVSVFVertexTrackLongitudinalDCAErrors;

    for (size_t i = 0; i < myParticles.size(); ++i)
    {
      //--- Store only tracks with true final flags. The reported contributor count is
      //--- also saved separately, with its difference from the final-flag count.
      if (!vtxFlags[i]) continue;

      float pt = myParticles[i].GetPt();
      thisCPVSVFVertexTrackPts.push_back(pt);
      float eta = myParticles[i].GetEta();
      thisCPVSVFVertexTrackEta.push_back(eta);
      float phi = myParticles[i].GetPhi();
      thisCPVSVFVertexTrackPhi.push_back(phi);

      float dca_xy     = std::numeric_limits<float>::quiet_NaN();
      float dca_xy_err = std::numeric_limits<float>::quiet_NaN();

      myParticles[i].GetDistanceFromVertexXY(
        kfp_vertex,
        dca_xy,
        dca_xy_err
      );
     
      thisCPVSVFVertexTrackTransverseDCAs.push_back(dca_xy);
      thisCPVSVFVertexTrackTransverseDCAErrors.push_back(dca_xy_err);

    }

    m_CPV_SVF_track_pT.push_back(thisCPVSVFVertexTrackPts);
    m_CPV_SVF_track_eta.push_back(thisCPVSVFVertexTrackEta);
    m_CPV_SVF_track_phi.push_back(thisCPVSVFVertexTrackPhi);
    m_CPV_SVF_vertex_KFP_DCA_t.push_back(thisCPVSVFVertexTrackTransverseDCAs);
    m_CPV_SVF_vertex_KFP_DCA_t_error.push_back(thisCPVSVFVertexTrackTransverseDCAErrors);

    int nTrueFlags = 0;
    for (unsigned int i = 0; i < vertex_size; ++i)
    {
      if (vtxFlags[i])
        ++nTrueFlags;
    }
    
    int CPV_SVF_BC = vertex_bc; 
    float CPV_SVF_vertex_x = myVertex.GetX();
    float CPV_SVF_vertex_y = myVertex.GetY();
    float CPV_SVF_vertex_z = myVertex.GetZ();
    float CPV_SVF_vertex_chisq = myVertex.GetChi2();
    int CPV_SVF_vertex_ndof = myVertex.GetNDF();  
    int CPV_SVF_n_vertex_contributors = myVertex.GetNContributors();
    int CPV_SVF_difference_contributors_true_vtxFlags = CPV_SVF_n_vertex_contributors - nTrueFlags;

    m_CPV_SVF_BC.push_back(CPV_SVF_BC);
    m_CPV_SVF_vertex_x.push_back(CPV_SVF_vertex_x);
    m_CPV_SVF_vertex_y.push_back(CPV_SVF_vertex_y);
    m_CPV_SVF_vertex_z.push_back(CPV_SVF_vertex_z);
    m_CPV_SVF_vertex_chisq.push_back(CPV_SVF_vertex_chisq);
    m_CPV_SVF_vertex_ndof.push_back(CPV_SVF_vertex_ndof);
    m_CPV_SVF_n_vertex_contributors.push_back(CPV_SVF_n_vertex_contributors);
    m_CPV_SVF_difference_contributors_true_vtxFlags.push_back(CPV_SVF_difference_contributors_true_vtxFlags);

    cpv_svf_by_bc[vertex_bc].push_back({  
    CPV_SVF_vertex_x,
    CPV_SVF_vertex_y,
    CPV_SVF_vertex_z,
    CPV_SVF_vertex_chisq,
    CPV_SVF_vertex_ndof,
    CPV_SVF_n_vertex_contributors
    });
    }
  }

  //--- Print the per-crossing event summary. NO SVF marks a retained crossing
  //--- with no corresponding SVF summary entry; the crossing inventory is still kept.
  std::cout << "===================================================================================\n";
  std::cout << " Event Summary\n";
  std::cout << " Total Number of Tracks per Event: "<<total_tracks_per_event<<std::endl;
  std::cout << "-----------------------------------------------------------------------------------\n";
  std::cout << " BC  # of Tracks   Source       X           Y          Z        Chi2    NDF  NContr\n";
  std::cout << "-----------------------------------------------------------------------------------\n";

  for (auto& bc_entry : tracks_by_bc)
  {
      int bc = bc_entry.first;
      int number_of_tracks_per_crossing = bc_entry.second.size();

      auto print_row = [&](const std::string& src, const VertexInfo& v) {
          std::cout << std::setw(3)  << bc << "  "
		                << std::setw(9)  << number_of_tracks_per_crossing << " "
                    << std::setw(10) << src << "  "
                    << std::setw(9)  << v.x << "  "
                    << std::setw(9)  << v.y << "  "
                    << std::setw(9)  << v.z << "  "
                    << std::setw(8)  << v.chi2 << "  "
                    << std::setw(4)  << v.ndof << "  "
                    << std::setw(4)  << v.ncontr << "\n";
  };

    const auto svf_it = svf_by_bc.find(bc);
    if (svf_it != svf_by_bc.end() && !svf_it->second.empty())
    {
        for (const auto& v : svf_it->second)
        {
            print_row("SVF", v);
        }
    }
    else
    {
    std::cout << std::setw(3)  << bc << "  "
              << std::setw(9)  << number_of_tracks_per_crossing << " "
              << std::setw(10) << "NO SVF" << "  "
              << std::setw(9)  << "-" << "  "
              << std::setw(9)  << "-" << "  "
              << std::setw(9)  << "-" << "  "
              << std::setw(8)  << "-" << "  "
              << std::setw(4)  << "-" << "  "
              << std::setw(4)  << "-" << "\n";
    }

    if (cpv_svf_by_bc.count(bc))
    {
        for (const auto& v : cpv_svf_by_bc[bc])
                print_row("CPV(SVF)",v);
    }

    if (cpv_bc_by_bc.count(bc))
    {
        for (const auto& v : cpv_bc_by_bc[bc])
                print_row("CPV(BC)",v);
    }

    std::cout << "-----------------------------------------------------------------------------------\n";
  }

  std::cout << "===================================================================================\n";
 
  //--- Fill both in-memory event trees, including an empty truth record in data.
  //--- End() explicitly writes the truth tree only when IS_SIMULATION is nonzero.
  m_reco_tree->Fill(); 
  m_truth_tree->Fill();

  return Fun4AllReturnCodes::EVENT_OK;
}

int PV::ResetEvent(PHCompositeNode * /*topNode*/)
{
  std::cout << "PV::ResetEvent(PHCompositeNode *topNode) Resetting internal structures, prepare for next event" << std::endl;
  return Fun4AllReturnCodes::EVENT_OK;
}

int PV::EndRun(const int runnumber)
{
  std::cout << "PV::EndRun(const int runnumber) Ending Run for Run " << runnumber << std::endl;
  return Fun4AllReturnCodes::EVENT_OK;
}

//--- Write the reconstructed tree, conditionally write truth, and close output.
//--- The configuration tree was written in Init(). Truth calculation eligibility
//--- is determined by node presence, but this explicit truth Write() is controlled
//--- by IS_SIMULATION.
int PV::End(PHCompositeNode * /*topNode*/)
{
  std::cout << "PV::End(PHCompositeNode *topNode) This is the End..." << std::endl;

  if (m_outfile) 
  { 

    m_outfile->cd();
    m_reco_tree->Write();

    recoConsts *rc = recoConsts::instance();
    bool is_sim = false;
    if (rc->FlagExist("IS_SIMULATION"))
    {
      is_sim = rc->get_IntFlag("IS_SIMULATION");
    }

    if (is_sim && m_truth_tree)
    {
      m_truth_tree->Write();
    }

    m_outfile->Close();
  }

  return Fun4AllReturnCodes::EVENT_OK;
}

int PV::Reset(PHCompositeNode * /*topNode*/)
{
 std::cout << "PV::Reset(PHCompositeNode *topNode) being Reset" << std::endl;
  return Fun4AllReturnCodes::EVENT_OK;
}

void PV::Print(const std::string &what) const
{
  std::cout << "PV::Print(const std::string &what) const Printing info for " << what << std::endl;
}
