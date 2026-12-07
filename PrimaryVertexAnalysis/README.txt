PRIMARY VERTEX ANALYSIS (PV)
Author: Adeeb Saed
Date: 12-06-2026

PV is a Fun4All analysis module for reconstructed primary vertices in sPHENIX
data and simulation. It reads existing vertices and tracks, records their
properties in ROOT TTrees, and optionally compares the supplied vertices with
KFVertex::ConstructPrimaryVertex fits.

The module has been run successfully with analysis build ana.585. 

ANALYSIS PATHS

- SVF: records every non-null vertex in SvtxVertexMap and its retrievable,
  silicon-seeded associated tracks.
- CPV(BC): optionally fits retained silicon-seeded tracks grouped by bunch
  crossing.
- CPV(SVF): optionally refits the retained tracks associated with each
  supplied SVF vertex.

The module does not run PHSimpleVertexFinder or propagate tracks itself. The
Fun4All macro determines which reconstruction and propagation subsystems run
before PV. The SVF branch prefix refers to the intended upstream finder.

ENVIRONMENT AND COMPILATION

The module has been run successfully with sPHENIX analysis build ana.585.
It requires the sPHENIX/Fun4All environment, ROOT, ACTS, and KFParticle.
KFParticle is required for compilation even when CPV is disabled at runtime.

Before compiling, edit the output-directory assignments in PV.cc as
described in the next section.

From the repository directory containing autogen.sh, configure.ac, and
Makefile.am, run:

    source /opt/sphenix/core/bin/sphenix_setup.sh -n ana.585
    mkdir -p build
    cd build
    bash ../autogen.sh --prefix="$HOME/local"
    make -j8 install

Replace $HOME/local with your preferred installation directory.
autogen.sh generates the build machinery and runs configure.

The header is installed under <prefix>/include/pv/, and the library is
installed under <prefix>/lib/. Make this installation available to your
Fun4All environment before running the analysis macro.

After subsequent source or header changes, rebuild from the configured
build directory:

    make -j8 install

Generated build files and compiled libraries are not included in this
repository.

SET THE OUTPUT DIRECTORIES BEFORE COMPILING

In PV::Init() in PV.cc, replace the two placeholder paths:

    if (is_sim)
    {
      outdir = "/path_to_simulation_output_directory/";
    }
    else
    {
      outdir = "/path_to_data_output_directory/";
    }

Use existing directories where you have write permission, and retain the
trailing /. For example, "./" writes into the working directory from which the
job is launched. Relative paths are resolved from that working directory, not
from the directory containing PV.cc.

The module does not create these directories. Create them before running, for
example:

    mkdir -p /your/chosen/output/directory

IS_SIMULATION selects which output directory is used. If the flag is absent or
zero, the data directory is used.

Output filenames have the form:

    PV_output_ChiCut_<integer ChiCut>_<configuration label>.root

Files are opened with ROOT's RECREATE option: an existing file with the same
path and name is overwritten. Use distinct configuration labels for different
runs, builds, selections, and concurrent jobs. ChiCut is converted to an
integer in the filename, so the label should distinguish configurations if
necessary.

REQUIRED INPUT NODES

SvtxVertexMap
  Required reconstructed vertices.

SvtxTrackMap
  Required reconstructed tracks.

SiliconTrackSeedContainer
  Fallback silicon-seed lookup when tracks store seed IDs rather than usable
  pointers.

TpcTrackSeedContainer
  Fallback TPC-seed lookup for cluster counts.

G4TruthInfo
  Optional truth particles and vertices.

SvtxPHG4ParticleMap
  Optional reconstructed-track to truth-particle associations.


Missing either reconstructed map aborts the event before the event trees are
filled. Tracks without a resolvable silicon seed are excluded. A missing TPC
seed gives a zero TPC-cluster count rather than rejecting the track.

Some production DSTs store tracks and seeds in separate files. Load the
corresponding track and seed DST streams through synchronized Fun4All input
managers when needed; the track DST alone may not provide the seed information
this analysis uses.

CONFIGURE THE MODULE IN FUN4ALL

The following is a registration example, not a complete DST-processing macro.
Load your compiled module library and include its installed PV.h before using
it. Register any required vertex reconstruction and propagation subsystems
first.

    auto* rc = recoConsts::instance();
    rc->set_IntFlag("IS_SIMULATION", 0);  // 0: data, 1: simulation
    rc->set_IntFlag("RUN_CONSTRUCT_PRIMARY_VERTEX", 0);

    auto* pv = new PV("PV");
    pv->setChiCut(1000.0f);
    pv->setVtxConfigLabel("DATA_run79513_ana585_example");

    // Example metadata; these must match your actual upstream finder settings.
    // Order: DCA, minimum pT, beam-line cut, quality, MVTX count,
    // require INTT, INTT count, outlier pair-cut distance in cm.
    pv->setVtxConfig(0.01f, 0.1f, 1.0f, 500.0f, 2, true, 1, 0.015f);

    se->registerSubsystem(pv);

Call the setters before Fun4All invokes Init().

- setChiCut() sets the cut passed to the optional CPV fits. Its default is
  200; it does not configure SVF.
- setVtxConfigLabel() sets the filename label. Its default is
  vtx_cuts_default.
- setVtxConfig() records configuration metadata only. It neither applies
  selections inside PV nor changes the upstream vertex finder. Its fields
  remain zero if the setter is not called.
- RUN_CONSTRUCT_PRIMARY_VERTEX enables both CPV paths when nonzero; an absent
  flag disables them.
- Truth calculations require both truth nodes, independently of IS_SIMULATION.
  Set IS_SIMULATION correctly because it also controls the explicit truth-tree
  write in End().

DcaCut, BeamLineCut, and OutlierPairCut are absolute distances in cm.
PV records the values supplied through setVtxConfig() without conversion.
These values should match those supplied to the upstream vertex finder.
Track pT is expressed in GeV using natural units (c = 1).

ROOT OUTPUT

reco_vertexTree
  Crossing inventories, reconstructed SVF vertices and track properties,
  track-to-vertex DCAs, optional CPV results, and timing.

truth_vertexTree
  Truth vertices, matching classifications, and matched/unmatched track
  information when truth inputs are available; explicitly written in
  simulation mode.

SVF_cfg_Tree
  One configuration record, filled and written during Init().


Event trees are filled once per event that reaches the end of process_event().
All three trees are booked even when optional analysis paths are unavailable.
Disabled CPV calculations leave their branches empty; consumers should not
assume every branch is populated.

Coordinates, DCAs, and position errors are stored in cm; multiply by 1e4 to
convert to microns. Phi is in radians, eta is dimensionless, and execution
times are in milliseconds. Truth time retains the framework's input units.

TRACK MULTIPLICITIES AND ARRAY INDEXING

Crossing arrays follow ascending crossing number. Nested reconstructed
crossing arrays use [crossing index][track index]. SVF arrays follow the
non-null vertices in input vertex-map order; nested reconstructed SVF arrays
use [vertex index][track index].

SVF_trackIDs is filled from each vertex's stored track list, retaining
retrievable tracks with a silicon seed. Its inner-vector length is the
retained associated-track multiplicity. Tracks assigned only through a later
track-side vertex_id update do not enter this list. Membership does not
guarantee that a track's pairwise PCA contributions survived the finder's
outlier rejection and entered the final position estimate.

The reconstructed SVF track IDs, pT, eta, phi, and ACTS DCA arrays share the
same track ordering. Truth-matched subsets do not necessarily have these same
lengths. SVF truth kinematics contain matched tracks only, while
crossing-level truth kinematics use -999 for unmatched tracks. The
crossing-level truth classification is 0 for unmatched, 1 for sPHENIX primary,
and 2 for secondary.

Matching-weight and embedding diagnostics are flattened across matched tracks
in the event; their outer index is not a vertex index. See the annotations in
PV.h and the branch definitions in PV.cc for each group.

The module itself does not impose a largest-vertex selection, a vertex-z
acceptance cut, or a minimum associated-track multiplicity. Apply these
selections explicitly in downstream analysis. Track-to-vertex DCA widths
measured with tracks used in vertex construction can contain autocorrelations;
they should not automatically be interpreted as independent pointing
resolution.

INITIAL VALIDATION

After configuring output paths and building, run a small sample with your
Fun4All macro. Check that the ROOT output opens, the event tree is populated,
SVF_cfg_Tree matches the settings supplied in the macro, and corresponding
reconstructed SVF track arrays have matching lengths. Use a distinct output
label for this test.
