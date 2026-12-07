#ifndef PV_H
#define PV_H

#include <fun4all/SubsysReco.h>

#include <vector> 
#include <string>

class PHCompositeNode;
class TFile; 
class TTree; 
class KFParticle; 
class KFVertex; 

//--- Analyze existing reconstructed vertices and tracks; optionally compare with
//--- KFParticle ConstructPrimaryVertex (CPV). SVF denotes PHSimpleVertexFinder.
//--- Truth quantities are filled only when the required truth nodes are available.
//--- Positions and DCAs use cm, track pT uses GeV, and phi uses radians.
class PV : public SubsysReco
{
 public:

  //--- Configure setters in the Fun4All macro before Init() is called.
  PV(const std::string &name = "PV");

  ~PV() override;

  //--- Opens the ROOT output and books the reconstructed, truth, and configuration
  //--- TTrees. The output-directory assignments are defined in PV.cc.
  int Init(PHCompositeNode * /*topNode*/) override;

  int InitRun(PHCompositeNode * /*topNode*/) override;

  //--- Clears event buffers, reads input nodes, and fills the event TTrees.
  int process_event(PHCompositeNode *topNode) override;

  int ResetEvent(PHCompositeNode * /*topNode*/) override;

  int EndRun(const int runnumber) override;

  //--- Writes the output trees and closes the file. IS_SIMULATION controls the
  //--- explicit truth-tree write; truth-node availability controls truth filling.
  int End(PHCompositeNode * /*topNode*/) override;

  int Reset(PHCompositeNode * /*topNode*/) override;

  void Print(const std::string &what = "ALL") const override;

  //--- Include helper function to set ChiCut in the Fun4All macro
  //--- ChiCut passed to the optional CPV fits, not to the SVF finder.
  void setChiCut(float ChiCut) { m_ChiCut = ChiCut; }

  //--- Include helper function to set SVF configuration parameters label in the Fun4All macro
  //--- Label included in the output filename; it does not configure reconstruction.
  void setVtxConfigLabel(const std::string& label) { m_VtxConfigLabel = label; }

  //--- Include helper function to set SVF configuration parameters in the Fun4All macro
  //--- Records metadata in SVF_cfg_Tree; configure the upstream finder separately.
  //--- Pass the same values used for the upstream finder: dca and beam
  //--- in cm, pT in GeV, cluster requirements as counts, and outlier
  //--- as the absolute outlier pair-cut distance in cm.
  void setVtxConfig(
    float dca,
    float pt,
    float beam,
    float qual,
    int nmvtx,
    bool req_intt,
    int nintt,
    float outlier)
  {
    m_SVF_cfg_DcaCut = dca;
    m_SVF_cfg_TrackPtCut = pt;
    m_SVF_cfg_BeamLineCut = beam;
    m_SVF_cfg_TrackQualityCut = qual;
    m_SVF_cfg_NmvtxRequired = nmvtx;
    m_SVF_cfg_RequireINTT = req_intt;
    m_SVF_cfg_NinttRequired = nintt;
    m_SVF_cfg_OutlierPairCut = outlier;
  }

 private:

  TFile *m_outfile = nullptr; 
  TTree *m_reco_tree = nullptr; 
  TTree *m_truth_tree = nullptr;
  TTree *m_SVF_cfg_tree = nullptr;

  //--- Define reconstructed TTree variables
  //--- Crossing arrays follow ascending crossing number. Nested reconstructed
  //--- arrays use [crossing index][track index] and retain silicon-seeded tracks.
  std::vector<int> m_event_bunch_crossings;
  std::vector<int> m_tracks_per_bunch_crossing;
  std::vector<std::vector<float>> m_all_tracks_per_bunch_crossing_pT;
  std::vector<std::vector<float>> m_all_tracks_per_bunch_crossing_eta;
  std::vector<std::vector<float>> m_all_tracks_per_bunch_crossing_phi;
  std::vector<std::vector<unsigned int>> m_trackIDs_per_bunch_crossing;
  //--- Raw input vertex-map size. Per-vertex arrays below skip null vertices.
  int m_n_vertices = 0;
  //--- One entry per stored SVF vertex, in input vertex-map iteration order.
  //--- The crossing is inferred from its first retained associated track.
  std::vector<int> m_SVF_BC; 
  std::vector<float> m_SVF_vertex_x;  
  std::vector<float> m_SVF_vertex_y; 
  std::vector<float> m_SVF_vertex_z;  
  std::vector<float> m_SVF_vertex_x_error;
  std::vector<float> m_SVF_vertex_y_error;
  std::vector<float> m_SVF_vertex_z_error; 
  //--- [vertex index][track index], aligned with reconstructed pT, eta, phi, and
  //--- ACTS DCA arrays. IDs come from the vertex's track list, retaining retrievable
  //--- tracks with a silicon seed. 
  //--- Membership does not establish that its PCAs survived outlier rejection.
  //--- Tracks assigned only through a later track-side vertex_id update
  //--- are not included in this list.
  std::vector<std::vector<unsigned int>> m_SVF_trackIDs; 
  std::vector<std::vector<float>> m_SVF_track_pT;
  std::vector<std::vector<float>> m_SVF_track_eta;
  std::vector<std::vector<float>> m_SVF_track_phi;
  std::vector<float> m_SVF_vertex_chisq;
  std::vector<unsigned int> m_SVF_vertex_ndof; 
  //--- Signed transverse (t) and longitudinal (l) track-to-vertex DCAs and their
  //--- errors from TrackAnalysisUtils::get_dca; these are not pairwise DCAs.
  std::vector<std::vector<float>> m_SVF_vertex_ACTS_DCA_t;
  std::vector<std::vector<float>> m_SVF_vertex_ACTS_DCA_t_error;
  std::vector<std::vector<float>> m_SVF_vertex_ACTS_DCA_l;
  std::vector<std::vector<float>> m_SVF_vertex_ACTS_DCA_l_error;

  //--- Optional CPV refit of each SVF vertex's retained associated tracks.
  //--- Track arrays contain only tracks accepted by the CPV output flags.
  //--- The difference field is GetNContributors() minus the number of true flags.
  std::vector<int> m_CPV_SVF_BC;
  std::vector<float> m_CPV_SVF_vertex_x; 
  std::vector<float> m_CPV_SVF_vertex_y; 
  std::vector<float> m_CPV_SVF_vertex_z; 
  std::vector<std::vector<float>> m_CPV_SVF_track_pT;
  std::vector<std::vector<float>> m_CPV_SVF_track_eta;
  std::vector<std::vector<float>> m_CPV_SVF_track_phi;
  std::vector<float> m_CPV_SVF_vertex_chisq;
  std::vector<int> m_CPV_SVF_vertex_ndof;
  std::vector<int> m_CPV_SVF_n_vertex_contributors; 
  std::vector<int> m_CPV_SVF_difference_contributors_true_vtxFlags;
  std::vector<std::vector<float>> m_CPV_SVF_vertex_KFP_DCA_t;
  std::vector<std::vector<float>> m_CPV_SVF_vertex_KFP_DCA_t_error;

  //--- Optional CPV fit using retained tracks grouped by crossing, independently
  //--- of SVF membership. Track arrays again contain only CPV-accepted tracks.
  std::vector<int> m_CPV_BC; 
  std::vector<float> m_CPV_BC_vertex_x; 
  std::vector<float> m_CPV_BC_vertex_y; 
  std::vector<float> m_CPV_BC_vertex_z;
  std::vector<std::vector<float>> m_CPV_BC_track_pT;
  std::vector<std::vector<float>> m_CPV_BC_track_eta;
  std::vector<std::vector<float>> m_CPV_BC_track_phi;
  std::vector<float> m_CPV_BC_vertex_chisq;
  std::vector<int> m_CPV_BC_vertex_ndof;
  std::vector<int> m_CPV_BC_n_vertex_contributors;
  std::vector<int> m_CPV_BC_difference_contributors_true_vtxFlags;
  std::vector<std::vector<float>> m_CPV_BC_vertex_KFP_DCA_t;
  std::vector<std::vector<float>> m_CPV_BC_vertex_KFP_DCA_t_error;

  //--- Timings in milliseconds: one upstream SVF value per event (-1 if absent),
  //--- and one value per performed CPV fit for the corresponding grouping.
  std::vector<float> m_SVF_execution_time_ms;
  std::vector<float> m_CPV_SVF_execution_time_ms;
  std::vector<float> m_CPV_BC_execution_time_ms;

  //--- Define truth TTree variables  
  //--- Truth vertices whose crossings contain retained reconstructed tracks.
  //--- Truth time is copied from the input; crossing is derived from that time.
  std::vector<int> m_truth_primary_vertex_id;
  std::vector<int> m_truth_vertex_BC;
  std::vector<int> m_truth_vertex_embed_id;
  std::vector<float> m_truth_vertex_x;
  std::vector<float> m_truth_vertex_y;
  std::vector<float> m_truth_vertex_z;
  std::vector<float> m_truth_vertex_t;

  //--- Truth-enabled track counts, first by SVF vertex and then by crossing.
  //--- Primary, secondary, and unmatched categories partition the retained tracks.
  std::vector<int> m_n_total_SVF_tracks;
  std::vector<int> m_n_total_SVF_tracks_primary_matched;
  std::vector<int> m_n_total_SVF_tracks_secondary_matched;
  std::vector<int> m_n_total_SVF_tracks_unmatched;
  std::vector<int> m_n_total_BC_tracks;
  std::vector<int> m_n_total_BC_tracks_primary_matched;
  std::vector<int> m_n_total_BC_tracks_secondary_matched; 
  std::vector<int> m_n_total_BC_tracks_unmatched;

  //--- [crossing index][track index]. Unmatched truth kinematics use -999;
  //--- truth_class is 0 (unmatched), 1 (sPHENIX primary), or 2 (secondary).
  std::vector<std::vector<float>> m_all_tracks_per_bunch_crossing_truth_pT;
  std::vector<std::vector<float>> m_all_tracks_per_bunch_crossing_truth_eta;
  std::vector<std::vector<float>> m_all_tracks_per_bunch_crossing_truth_phi;
  std::vector<std::vector<int>> m_all_tracks_per_bunch_crossing_truth_class;
  //--- Per-vertex truth-matched subsets. Track IDs are reconstructed IDs;
  //--- PIDs identify the matched truth particles.
  std::vector<std::vector<unsigned int>> m_SVF_primary_trackIDs;
  std::vector<std::vector<unsigned int>> m_SVF_secondary_trackIDs;
  std::vector<std::vector<int>> m_SVF_primary_trackPIDs;
  std::vector<std::vector<int>> m_SVF_secondary_trackPIDs;
  //--- Matched tracks only, grouped by vertex; no placeholders for unmatched
  //--- tracks, so these inner lengths need not equal those of m_SVF_trackIDs.
  std::vector<std::vector<float>> m_SVF_track_truth_pT;
  std::vector<std::vector<float>> m_SVF_track_truth_eta;
  std::vector<std::vector<float>> m_SVF_track_truth_phi;

  //--- Reconstructed properties split into matched and unmatched subsets,
  //--- each with layout [vertex index][track index within that subset].
  std::vector<std::vector<float>> m_SVF_unmatched_track_x;
  std::vector<std::vector<float>> m_SVF_unmatched_track_y;
  std::vector<std::vector<float>> m_SVF_unmatched_track_z;
  std::vector<std::vector<float>> m_SVF_matched_track_x;
  std::vector<std::vector<float>> m_SVF_matched_track_y;
  std::vector<std::vector<float>> m_SVF_matched_track_z; 

  std::vector<std::vector<float>> m_SVF_unmatched_track_pT;
  std::vector<std::vector<float>> m_SVF_unmatched_track_eta;
  std::vector<std::vector<float>> m_SVF_unmatched_track_phi;
  std::vector<std::vector<float>> m_SVF_matched_track_pT;
  std::vector<std::vector<float>> m_SVF_matched_track_eta;
  std::vector<std::vector<float>> m_SVF_matched_track_phi; 

  std::vector<std::vector<unsigned int>> m_SVF_unmatched_track_n_silicon_clusters;
  std::vector<std::vector<unsigned int>> m_SVF_matched_track_n_silicon_clusters;  
  std::vector<std::vector<unsigned int>> m_SVF_unmatched_track_n_tpc_clusters;
  std::vector<std::vector<unsigned int>> m_SVF_matched_track_n_tpc_clusters;

  //--- Matching diagnostics are flattened across matched tracks in the event.
  //--- The nested arrays hold weight bins and particle counts for each such track;
  //--- their outer index is not a vertex index. Embed IDs follow the same tracks.
  std::vector<float> m_SVF_matched_track_max_truth_weight;
  std::vector<std::vector<float>> m_SVF_matched_track_truth_weights;
  std::vector<std::vector<int>> m_SVF_matched_track_n_truth_particles_per_weight;

  std::vector<int> m_SVF_matched_track_embed_ID;

  //--- Define SVF vertex configuration TTree variables 
  //--- Written once during Init(). Defaults remain zero unless setVtxConfig()
  //--- is called; zero values do not describe inferred production settings.
  float m_SVF_cfg_DcaCut = 0;
  float m_SVF_cfg_TrackPtCut = 0;
  float m_SVF_cfg_BeamLineCut = 0;
  float m_SVF_cfg_TrackQualityCut = 0;
  int m_SVF_cfg_NmvtxRequired = 0;
  bool m_SVF_cfg_RequireINTT = 0;
  int m_SVF_cfg_NinttRequired = 0;
  float m_SVF_cfg_OutlierPairCut = 0;

  //--- Set default value of ChiCut
  //--- If the ChiCut is not set in the Fun4All macro, it will resort to this value 
  float m_ChiCut = 200;

  //--- Set default value of SVF configuration parameters label
  //--- If the SVF configuration parameters label is not set in the Fun4All macro, it will resort to this value
  std::string m_VtxConfigLabel = "vtx_cuts_default";

};

#endif // PV_H
