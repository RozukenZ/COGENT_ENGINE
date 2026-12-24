# COGENT Engine CI/CD Pipeline Report

- **Timestamp**: 2026-12-24 19:46:53
- **Overall Gate**: **GREEN (ALL STAGES PASSED)**

## Pipeline Stages
| Stage | Status | Time (s) | Metrics / Summary |
|-------|--------|----------|-------------------|
| Stage 1: Shader Compile & SPIR-V Embed | **PASS** | 0 | Skipped via flag |
| Stage 2A: Build Debug x64 (4 Targets) | **PASS** | 102.39 | Targets=4, Warnings=2 |
| Stage 2B: Build Release x64 (4 Targets) | **PASS** | 184.13 | Targets=4, Warnings=0 |
| Stage 3: Tier 1 Unit Tests (CTest) | **PASS** | 1.93 | Config=Release, 63 Unit Suites |
| Stage 4: Tier 2 Feature Tests (CTest) | **PASS** | 7.73 | Config=Release, 54 Feature Suites + Scorecard |
| Stage 5 (Debug): Vulkan Integration | **PASS** | 38.78 | Exit=0, VUID=0, Err=0, Suites=73/73, AvgFPS=146 |
| Stage 5 (Release): Vulkan Integration | **PASS** | 8.68 | Exit=0, VUID=0, Err=0, Suites=73/73, AvgFPS=270.9 |

---

# COGENT Engine Automated Unit & Feature Test Report

- **Result**: 131/131 PASSED (0 FAILED)
- **Total Execution Time**: 4338.91 ms

| Tier | ID | Test Suite | Status | Time (ms) | Verification Metrics |
|------|----|------------|--------|-----------|----------------------|
| UNIT | `U01` | HashedString_xxHash64_FName | **PASS** | 8.10 | RefVec=OK, FlipBits=35/64, Collisions=0/10000, Eq=1 |
| UNIT | `U02` | BinaryAsset_Codecs_CRC32 | **PASS** | 0.17 | CRC32=0xCBF43926, MaxQuatErr=0.0024deg, MaxNrmErr=0.0280deg, FP16Err=0.0e+00 |
| UNIT | `U03` | SAH_BVH_BLAS_TLAS_Refit | **PASS** | 33.71 | Slab=1, Hits=170, Diff=0, MaxErr=0.0e+00, Speedup=121.0x, Refit=1 |
| UNIT | `U04` | SVGF_Weights_And_Moments | **PASS** | 0.02 | Var=0.0890, N=20, wFlat=0.989, wPerp=0.0000, wDepth=0.0000 |
| UNIT | `U05` | RenderGraph_TransientAliasing | **PASS** | 0.03 | SeqSavings=83.3% (1048576/6291456 B), OverlapSafe=1 |
| UNIT | `U06` | GpuBreadcrumbs_RingAndDump | **PASS** | 2.58 | RingCount=64/64, Order=1, Dump=1 |
| UNIT | `U07` | MeshSimplifier_QEM_LOD | **PASS** | 5.43 | In=1984 -> LOD50=992 -> LOD25=496, NaN=0, Degen=0 |
| UNIT | `U08` | SplineSystem_CatmullRom_Mesh | **PASS** | 0.11 | C1=1 (posJ=0.0e+00, tanJ=0.0e+00), Len=20.79m, MeshV=196 |
| UNIT | `U09` | ObjectPool_ZeroAlloc_GenGuard | **PASS** | 0.01 | Val=1, StaleRej=1, DoubleRelRej=1, Allocs=1 |
| UNIT | `U10` | CVarSystem_Parse_Autocomplete | **PASS** | 0.07 | SetOk=1, Cb=1, UnkRej=1, AutoCmp=1 |
| UNIT | `U11` | InputAction_Buffer_Deadzone | **PASS** | 2.57 | DZ=1 (in=0.00,out=0.50), Buf1=1, Buf2=1, Exp=1, JSON=1 |
| UNIT | `U12` | AI_GOAP_UtilityAI_EQS | **PASS** | 0.02 | GOAP=3 steps, Util=Heal(0.85), EQS_Cover=(-2.0,0.0,occ=1) |
| UNIT | `U13` | VirtualCamera_Spring_PhysFOV | **PASS** | 0.01 | FOV50mm=26.991deg, SpringFinal=10.0000, Max=10.0000 (0-overshoot) |
| UNIT | `U14` | Skeleton_AutoMap_And_IK | **PASS** | 0.09 | Avatar=1 (15/15 req, 17 tot), 2BoneErr=0.0e+00, FABRIKErr=1.6e-05 |
| UNIT | `U15` | ShaderStyle_Global_And_Tonemap | **PASS** | 0.01 | Presets=7, GlobalNeutral=1, ACES_Mono=1 (f(50)=1.0000) |
| UNIT | `U16` | AdvancedMaterial_And_PostProcess | **PASS** | 0.01 | Charlie(grazing=0.637 > headon=0.005), ClearCoat=0.85 |
| UNIT | `U17` | RadianceCascades_Intervals_Energy | **PASS** | 0.01 | Int0=[2,8] Int3=[128,512], Furnace=1.0000, OccLeak=0.0000, Bleed=1.89>0.15 |
| UNIT | `U18` | ReSTIR_WRS_128Lights_Unbiased | **PASS** | 4.29 | GT=31.61, WRSBias=0.08% (<3%), ReuseBias=0.72%, VarDrop=74.2%, 0NaN=1 |
| UNIT | `U19` | PathTracer_MIS_RR_Furnace | **PASS** | 0.87 | Furnace=1.0000 (~1.0), RRBias=0.18% (GT=3.33/Est=3.34), MIS_Err=0.0e+00, 0NaN=1 |
| UNIT | `U20` | SVO_SDFGI_ConeMath_And_SdBox | **PASS** | 0.01 | SdBox(Surf=0.00,In=-1.00,Out=1.50), D(1)=2.00, Mip=3.00 |
| UNIT | `U21` | WFC_ShannonEntropy_AC3_Bitmask | **PASS** | 0.08 | H(8)=2.0794(ln8=2.0794), H(1)=0.00, H(skew)=0.5623, Rot=1, AC3Prune=1, ContraDet=1 |
| UNIT | `U22` | MarchingCubes_IsoInterp_Tables_Normals | **PASS** | 0.01 | Tables256=1(Tris=820), Interp(x=1.00,Safe=1), GradDot=1.00000 |
| UNIT | `U23` | ProceduralNoise_Bridson_Thermal_Worley | **PASS** | 0.95 | Bridson(N=114,MinD=1.502m>=1.5,Viol=0), Thermal(2.60->1.37,Mono=1,dM=3.3e-05), Warp=0.38 |
| UNIT | `U24` | TreeGenerator_PipeModel_LSystem_SpaceCol | **PASS** | 0.01 | Pipe(r=0.2427==0.2427), LSystem(len2=61,bal=0), SpaceColDir=(0.00,0.00,1.00) |
| UNIT | `U25` | Tilemap2D_Blob47LUT_Projections | **PASS** | 0.02 | BlobLUT(Unique=47/47,Iso0=0,Full255=46), DiagGuard=1, ProjInv3Modes=1 |
| UNIT | `U26` | Physics2D_SAT_OneWay_Raycast_CircleCast | **PASS** | 0.01 | SAT(pen=0.20,Sep=1,RotC=1), Ray=4.50m(exp=4.5), CircCast=4.00m(exp=4.0) |
| UNIT | `U27` | Lighting2D_VisibilityPoly_RaySeg_Atten | **PASS** | 0.01 | RaySeg(t=3.00==3.0), Atten(0=2.00,Mid=1.00,Back=0.00,Out=0.00), PIP=1 |
| UNIT | `U28` | Camera2D_PixelSnap_Parallax_Confine | **PASS** | 0.01 | Snap16=(1.2500,2.8125,err=0.0000px,View=1), Par0.25=(2.50,1.00), Room=(6.0,-3.0) |
| UNIT | `U29` | MSDF_Median_CornerSharpness_And_I18n | **PASS** | 0.05 | Med=1, 4Corners(MSDF=0.0000tx<0.02,SDF=0.302tx>0.15), In=2.00/Out=-1.95, AA=1 |
| UNIT | `U30` | UI_NineSlice_Tween_Colorblind_W2S | **PASS** | 0.01 | 9Slice4x(C=12,Ctr=376)=1, Tween(Mid=45.0,End=50.0)=1, W2S=(960,540)=1, Machado=1 |
| UNIT | `U31` | XPBD_Distance_DihedralBend_TetVolume | **PASS** | 0.01 | Dist(1.8->1.0000==1.0)=1, Bend(z=0.70->-0.00)=1, TetVol(0.1667==0.1667)=1 |
| UNIT | `U32` | Fluid_ShallowWater_And_PBF_Kernels | **PASS** | 0.04 | Poly6(0=147.1>Mid=62.1>Out=0)=1, Spiky(gx=-1819.2<0)=1, SW(h0=0.94,NrmLen=1.000)=1 |
| UNIT | `U33` | Voronoi3D_HalfSpaceClip_VolumeConservation | **PASS** | 0.03 | BoxV=8.0000, DiagHalf=4.0000(Cap=5.657==5.657), Sum=8.0000==8.0 |
| UNIT | `U34` | Vehicle_Pacejka_Ackermann_Suspension | **PASS** | 0.00 | Pacejka(Opt=1.14>Slide=1.09)=1, Ack(In=28.5>Out=22.2,Err=0.00000)=1, Susp(Static=4560N<Comp=10560N)=1 |
| UNIT | `U35` | Char3D_CollideSlide_Slope_SolarElevation | **PASS** | 0.02 | Slide(Err=0.000000)=1, Slope(30W/60B)=1, Sun(06=0.0,12=90.0,18=-0.0,00=-90.0,K=3042<6200)=1 |
| UNIT | `U36` | GAS_Tags_Mitigation_Ballistic_PN | **PASS** | 0.01 | Tags(Hier)=1, Mitig(HS100=100.0,Limb=18.75)=1, Ballistic(Y=30.0,Z=10.0)=1, PN(Ax=70.6>5)=1 |
| UNIT | `U37` | RPG_Inventory_Stacking_Crafting_LootCDF | **PASS** | 0.04 | Stack(25+15=30+11)=1, Eq(Atk=18,Arm=35)=1, Craft=1, LootCDF=1, CycleDet=1 |
| UNIT | `U38` | AdvNav_FlowGradient_SuspicionDecay_SquadTokens | **PASS** | 0.04 | FlowGrad(+X=1.00,+Y=1.00)=1, Susp(0.40->1.00->0.60,LKP=1)=1, Squad(Cap2=2,Re=1,Exp=0)=1 |
| UNIT | `U39` | MeshEditor_FreezeTransform_Origin_DeletePrune | **PASS** | 0.02 | Freeze(Drift=0.00e+00<1e-4,M=I)=1, SetOrigin(dx=4.0,WDrift=0)=1, DelFace(4v->3v)=1, Tan=1 |
| UNIT | `U40` | DQS_180Twist_Volume_WeightBrush_Armature | **PASS** | 0.01 | Twist180(DQS=0.2500m==0.25,LBS=0.0000m,Anti=1)=1, Armature(Extr+Sub+Mir=1,Bones=4)=1 |
| UNIT | `U41` | FCurve_BezierNewton_C1_EulerUnwrap | **PASS** | 0.01 | Newton(MaxErr=1.2e-07<1e-4,C1=0.0010)=1, Euler(175->185->195)=1, Cycles=1 |
| UNIT | `U42` | WorldPartition_CellHash_FloatingOrigin_FP64Precision | **PASS** | 0.01 | Cell=1, Dist=5.00, Raw100km=2.47e-03>1e-3, Rebased=4.43e-07<1e-5(1), Layer=1 |
| UNIT | `U43` | DeltaPatcher_ChaCha20_RFC8439_CRC32_RollingHash | **PASS** | 0.07 | CRC32(0xCBF43926)=1, Roll256=1, RFC8439=1, Auth(Enc=1,Dec=1,BadKey=1,Tamper=1) |
| UNIT | `U44` | SaveGame_Vars_Metadata_AtomicWrite_ZeroTmpLeftover | **PASS** | 9.10 | Write=1, NoTmp=1, Meta(CRC=0xE19F8046,Map=1,Play=142.5)=1, List=1 |
| UNIT | `U45` | Platform_Monitors_RumbleDecay_BGRA_Swizzle | **PASS** | 0.08 | Monitors=2(1920x1080@240Hz)=1, Motor(65535->32768->0)=1, Swizzle=1 |
| UNIT | `U46` | ViewportRmb_ShortClick_HoldCancel_DragAndReturnCancel | **PASS** | 0.00 | ShortClick=1, Hold350msBlk=1, DragReturnBlk=1 |
| UNIT | `U47` | Typography_ModernFontResolution_WeightSeparation | **PASS** | 0.23 | Reg=SegUIVar.ttf, Semi=seguisb.ttf, Mono=CascadiaMono.ttf, Distinct=1 |
| UNIT | `U48` | VirtualCam_SightlineRaycast_PipDrawerMinimizePullUp | **PASS** | 0.00 | RayHit(6.00m==6.0)=1, PullBar(DownMin=1,UpPop=1)=1, MultiCam=1 |
| UNIT | `U49` | Skinning512_HierarchyAncestorAutoMap_DecoyJntRejected | **PASS** | 0.19 | MaxBones=512, Req=15/15, LU=287(287), RU=288(288), SkinPal=300(300) |
| UNIT | `U50` | BatchAnimImport_ExtensionFilter_FolderScan_DuplicateSkip | **PASS** | 4.81 | Ext=1, Scan=2(2), Pass1(Imp=2,Fail=0), Pass2DupSkip(Imp=0,Skip=2) |
| UNIT | `U51` | SubMeshDetacher_CompactRemap_ClearSkinWeights_ZeroWorldDrift | **PASS** | 0.01 | Verts=4(4), Tris=2(2), SkinCleared=1, PivotErr=7.5e-09, WorldDrift=2.4e-07(<1e-5) |
| UNIT | `U52` | WaterFlowDirection_WindAzimuthPitch_360TurntableVector | **PASS** | 0.01 | WaterDir4Err=8.7e-08(<1e-5), Wind3DLenErr=6.0e-08, ElevZ=0.500 |
| UNIT | `U53` | BehaviorSync_ClayShadeModeMapping_DefaultLitClay | **PASS** | 0.02 | Shaded->LitClay(1)=1, Tex->2=1, Flat->0=1, PreviewSPV(v=7532,f=16068)=1 |
| UNIT | `U54` | PopupLayoutGuard_600FrameZeroDrift_MultiResClamp | **PASS** | 0.00 | Frames=600, HeightDrift=0.0px, ListH=342px, MultiRes3Clamp=1 |
| UNIT | `U55` | CustomLayerManager_CRUD_ColorSoloLock_Matrix_SaveLoad | **PASS** | 1.69 | AddDup=1, Ren=1, SoloRestore=1, Lock=1, MatrixSym=1, SaveLoad=1, Del=1 |
| UNIT | `U56` | LivePiP_CameraBrainLookParity_And_SceneShaderSPIRV | **PASS** | 0.02 | AimDot=1.000000, FovErr=0.0e+00, Preset=2, PreviewSPV(v=7532,f=16068)=1 |
| UNIT | `U57` | CustomShaderLib_All6Templates_SPIRV_And_BadSyntaxReject | **PASS** | 1005.28 | Compiled=6/6, MinSPIRV=17348B, BadSyntaxRejected=1 |
| UNIT | `U58` | UniversalAutoIK_ArbitraryChains_FootPinning_PoseMirror | **PASS** | 0.12 | Arm3(err=0.0000m,len=4.5e-08)=1, Chain5(n=5)=1, FootPins(lf=0.0000,rf=0.0000)=1, Mirror=7 |
| UNIT | `U59` | AntiTunnelCCD_DtInvariantDamping_14BodyCapsules_ZeroClip | **PASS** | 4.05 | CCD35ms(x=-5.09<0,hit=1)=1, XPBDSwept(tun=0)=1, Caps=15(>=14), Pen=0.0000m(<1mm), Swing=12.4deg |
| UNIT | `U60` | FluidHairCloth_BindPoseClearance_CriticallyDamped_IdleVsRun | **PASS** | 6.23 | BindCalm=0.02deg(<2)=1, Idle=0.02deg(<6)=1, Run=11.5deg(8..45)=1, Settle=0.03deg(<2.5)=1 |
| UNIT | `U61` | SoftTissue_ChestAndThigh_AnisotropicEllipsoid_FootstepRecoil | **PASS** | 3.51 | Tags(C=2,T=2)=1, Idle(0.00/0.00mm)=1, Land(C=6.1mm,T=3.6mm)=1, Settle(0.07/0.00)=1, InwardY=-1.47mm(>=-3.1)=1 |
| UNIT | `U62` | EditModelHistory_64Cap_DragCoalescing_BranchClear | **PASS** | 0.80 | Coalesce120->1=1, UndoErr=0.0e+00(<1e-6)=1, BranchClrRedo=1, Cap64=64(1) |
| UNIT | `U63` | SwingTwist_ExactDecomp_AntiTwistElbowWrist_ZeroHyperExt | **PASS** | 0.04 | Decomp(dot=1.00000,tw=40.0,sw=55.0)=1, Elbow(tw=8.0<=10,hyp=0.00==0)=1, Wrist(tw=45.0<=46)=1 |
| UNIT | `U64` | ScaleInvariantRetarget_100xScaleRig_001xMicroRig_ProportionalClamp | **PASS** | 0.09 | 100xRig(dZ=-0.0820m==-0.0820m,HeadZ=1.56m)=1, Micro0.0168m(H=0.0168,dZ=-0.00084==-0.00084)=1, CorruptClamp(0.00756<=0.00756)=1 |
| UNIT | `U65` | ScaleSafeSpringBone_MicroRigFloor_PostColAngleCap_AnchorSafeTag | **PASS** | 2.82 | AnchorSafe(Hub=None,Kids=Rib)=1, MicroRad=0.0009m(<0.003)=1, MicroIdleDefl=0.03deg(<=28)=1 |
| UNIT | `U66` | RelaxedPhysicsPresets_DefaultRelaxed_Monotonic4Tiers_OffZero | **PASS** | 4.27 | DefRel=1, Off=0.00(==0), Relaxed=8.54(3..20), Natural=13.25, Dynamic=18.86, Mono=1 |
| UNIT | `U67` | SceneSerializerV2_EscapedNamesPaths_FullActor_CustomLayers_V1Compat | **PASS** | 11.91 | V2=1(Bak=1,RT=4,Layer=8) | V1Compat=1 |
| UNIT | `U68` | GltfOverhaul_PercentURI_Base64_ScaleNorm_StripFan_PBRGuard | **PASS** | 3.79 | URI=1 B64=1 Giant6848->1.75m=1 NormUntouch=1 Strip+PBRGuard=1 |
| UNIT | `U69` | BlendLoader_SDNA_GzipInflate_CompressionDetect_SyntheticQuadMesh | **PASS** | 1.29 | Magic+Ext=1 GzipInflate=1 SynBlend306(Quad->2Tris=2,Ver=306)=1 |
| UNIT | `U70` | BlendRig_Bip001ConcatAvatar15of15_And_SparseMorphEval | **PASS** | 0.12 | ReqAvatar=15/15 ExactLimbs=1 MorphEval=1 |
| FEATURE | `F01` | BinaryAsset_Mmap_Corruption | **PASS** | 14.53 | CMesh=29.8%(mmap=1), BitflipRej=1, CAnim=7.5%(strip=2596) |
| FEATURE | `F02` | VFS_3LayerPriority_Security | **PASS** | 3.09 | Hot20=1, Pak10=1, Disk0=1, TraversalBlocked=1 |
| FEATURE | `F03` | SVGF_1SPP_Denoise_Quality | **PASS** | 2.12 | VarDrop=99.5% (In=0.0678->Out=0.0004), Edge=0.33/0.36, 0NaN=1 |
| FEATURE | `F04` | PrefabSystem_Save_Spawn_Revert | **PASS** | 8.00 | Saved=1, Spawned=10/10, Revert=1 |
| FEATURE | `F05` | SceneSerializer_FullRoundTrip | **PASS** | 6.23 | Saved=1, Loaded=1, Actors=2/2, Match=1 |
| FEATURE | `F06` | EmbeddedShaders_SPIRV_Integrity | **PASS** | 0.40 | ValidSPIRV=28/28 |
| FEATURE | `F07` | RenderGraph_Aliasing_Stress20 | **PASS** | 0.01 | 16-RT FrameGraph: 39.7% VRAM saved (63.0MB -> 38.0MB), Overlaps=0 |
| FEATURE | `F08` | RadianceCascades_ColorBleed_4Casc | **PASS** | 0.00 | MonotonicBilinear=1, FurnaceErr=0.0e+00, Bleed=1.89>0.15, 0NaN=1 |
| FEATURE | `F09` | ReSTIR_SpatialTemporal_MClamp | **PASS** | 4.41 | SafeZero=1, MClamp=21<=21, W=1.62, Bias=0.72%, VarDrop=74.2% |
| FEATURE | `F10` | PathTracer_CornellBox_SAHBVH | **PASS** | 0.83 | 16-SPP SAH-BVH Cornell: RedBleed=0.204, GreenBleed=0.089, Furnace=1.000, 0NaN=1 |
| FEATURE | `F11` | SVO_64Cube_SDFGI_DFAO | **PASS** | 7.92 | 64^3 SVO=35833 (88.7% sparse), SdfErr=0.000<=0.25, DFAO(Corner=0.13/Open=1.00), RedGI=0.78 |
| FEATURE | `F12` | WFC_Dungeon16x16_Topology_Mesh | **PASS** | 12.72 | 3x 16x16 Presets: Contra=0, Edges=480/100%, MaxSolve=0.40ms(<20ms), Walk=251, Tris=17760, BadMesh=0 |
| FEATURE | `F13` | MarchingCubes_32Cube_Sphere_Cave_Mesh | **PASS** | 13.86 | Sphere32^3(RadErr=0.0076m<=0.05,Wind=0.9995), 3xCave(Tris=10916,Max=4.8ms), Bad=0 |
| FEATURE | `F14` | Terrain_WarpedCanyon_Thermal_Foliage | **PASS** | 5.37 | Canyon65^2(dH=15.8m,Slope=6.43->1.16,Mono=1), BridsonFoliage(N=64,Viol=0) |
| FEATURE | `F15` | TreeGenerator_SpaceCol120_LSystem_Mesh | **PASS** | 0.36 | SpaceCol120(Br=87>30,r=0.21->0.032,Mono=1,Tris=1438), LSys(Br=74,Tris=1832), Bad=0 |
| FEATURE | `F16` | Tilemap2D_AutoTile_Grid_Mesh_RoundTrip | **PASS** | 0.03 | AutoTile(Int=46==46,Iso=0==0,Inner=45!=46), 3ModesMesh(HexTris=276,Bad=0) |
| FEATURE | `F17` | Physics2D_Platformer_Coyote_OneWay_Slope | **PASS** | 0.02 | Coyote(80ms=1,150msBlk=1), OneWay(Up=2.96m>2.2,Land=1), VarJumpCut=1 |
| FEATURE | `F18` | Lighting2D_4Wall_Shadows_FogOfWar_Perf | **PASS** | 0.07 | 4WallVis(Front=1,Behind=0,Gap=1,V=60,Time=0.014ms), FoW(Vis=1,Mem=1) |
| FEATURE | `F19` | Camera2D_Hitstop60ms_SceneParallax | **PASS** | 0.01 | ParallaxScene(Sky=10.0,Mtn=7.5,FG=0.0), Hitstop60ms(Frozen=3/3,TotalFrz=60ms,Rec=0.016s) |
| FEATURE | `F20` | Localization_CSV_JSON_Plural_HotSwap | **PASS** | 0.08 | CSV=1, JSON=1, EN(Pl='1 apple'/'5 apples')=1, ID(Save='Simpan Progres',Pl='5 apel')=1, Fallback=1 |
| FEATURE | `F21` | UI_LayoutGroup_HBox_VBox_Grid_FocusNav | **PASS** | 0.00 | 6Kids(HBox=1,VBox=1,Grid3x2=1,0-Overlap), FocusCycle(0->1->4->3->0)=1 |
| FEATURE | `F22` | XPBD_Cloth16x16_SphereDrape_SoftBodyVol_Perf | **PASS** | 17.70 | Cloth16x16(Stretch=1.0259,Avg=0.275ms,Drape=1.00/0.27,Imp=6626), Soft(Vol=1.0000,Tets=40), Rope=1 |
| FEATURE | `F23` | Fluid_ShallowWater64_PBF1024_Stability | **PASS** | 297.90 | SW64(E=11.43->0.41,NaN=0), PBF1024(Rho=0.963[0.85..1.15],Step=10.62ms,NaN=0), Lazy=1 |
| FEATURE | `F24` | Voronoi16_Cube8m3_StructuralBFS_DebrisPool | **PASS** | 0.43 | Vor16(Vol=8.0000m3/8.0,Bonds=52,Time=0.36ms), BFS(Del1->0,Del2->2), Pool=1 |
| FEATURE | `F25` | Vehicle3D_120Steps_Acceleration_Suspension_Drift | **PASS** | 0.09 | Run120(V=13.7m/s>10,Y=12.3m,MinZ=0.86m,Gnd=4/4), DriftTurn(X=1.86m,Z=1.05m,NaN=0) |
| FEATURE | `F26` | Char3D_StepUp_SteepSlope_MovingPlatform_Vault | **PASS** | 0.02 | Step0.35(Z=0.35m)=1, Steep60(Z=0.00m)=1, MovPlat(X=1.97m)=1, Vault1m(Z=1.00m)=1 |
| FEATURE | `F27` | GAS_Fireball_Cooldown_Stun_Headshot_Homing | **PASS** | 0.03 | GAS(MP 100->80->60,CD=1,StunExp=1)=1, Headshot(HS=50.0,Sw=60.0)=1, Homing(Hit=1,VHP=70.0)=1 |
| FEATURE | `F28` | RPG_Loot10k_Dialogue3Choice_QuestDAG_JSON | **PASS** | 0.27 | Loot10k(MaxErr=0.54%<=2%)=1, DlgGate=1, QuestDAG(Valid=1,Q1Done=1,Q2Act=1,HUD=1)=1, JSON=1 |
| FEATURE | `F29` | AdvNav_JPS64_Funnel_FlowField1k_Octree3D | **PASS** | 2.79 | JPS64(Len=146.95==146.95,Spd=11.0x>=4x,Nodes=11/2006,Fun=7<126)=1, FF1k(0.007ms<1.5)=1, Oct3D(Wps=2,N=1353)=1 |
| FEATURE | `F30` | MeshEditor_Solidify_Mirror_Array_Subdiv_Separate | **PASS** | 0.09 | Stack(2->12->24->120,NaN=0,Deg=0)=1, Subdiv(8/32)=1, Merge24->Sep(2 parts:12+12)=1 |
| FEATURE | `F31` | GVB64_CloseThighs_ZeroBleed_WeightBrush | **PASS** | 15.50 | GVB64(Bleed=0.00168<0.01,Self=1.00,SumErr=1.2e-07,15.1ms)=1, Brush(Add=78,Blur=78,Err=1.2e-07)=1 |
| FEATURE | `F32` | NLA_PoseMirror_OnionSkin_IKBake_RootMotion | **PASS** | 0.09 | NLA(1.0->5.0->9.0)=1, Mir=1, Onion=4, IKBake(MaxErr=0.00019m<0.002)=1, RootMot(dY=3.0)=1 |
| FEATURE | `F33` | WorldPartition_20km_200Actors_Stream250m_Rebase15km | **PASS** | 0.07 | Cells(6/196,InR=1,Out=1), Actors(8/200), Rebase=2, MaxErr=6.39e-06<1e-5(1), Unload=1 |
| FEATURE | `F34` | DeltaPatch1MB_5PctEdit_CPakChaCha20Encrypt_TamperReject | **PASS** | 39.70 | Delta1MB(4.92%<15%,Exact=1,BadRej=1), CPakEnc(Save=1,Dec=1,WrongKeyRej=1,TamperRej=1) |
| FEATURE | `F35` | SaveGame_3Actors_TransformRestore_1ByteCorruptReject_AutoSave | **PASS** | 14.82 | Save=1, AutoSave=1, Restore(MaxErr=0.0e+00<1e-4,Vars=1,GAS=1)=1, Corrupt1BRej=1 |
| FEATURE | `F36` | Platform_PNGScreenshot_HeaderVerify_XInputRumbleSafe | **PASS** | 7.89 | PNG(64x48,12404B>1KB,Hdr=1)=1, RumbleSafe(52428->26214->0)=1 |
| FEATURE | `F37` | ViewportRmb_CameraLookFly_OverlayGizmoSuppression | **PASS** | 0.00 | FlyBlk=1, OverlayBlk=1, GizmoBlk=1, OrbitBlk=1, FollowupClick=1 |
| FEATURE | `F38` | Typography_TrueTypeSFNTHeaders_All4WeightsValid | **PASS** | 0.42 | SFNT_TTF(Reg=1,Semi=1,Bold=1,Mono=1) |
| FEATURE | `F39` | VirtualCam_MultiCamSelector_PullUpIncremental_SightlineNearest | **PASS** | 0.01 | MultiCam(Init=0,Sel3=2), IncDragUp=1, ClickPop=1, NearestHit(Idx=1,4.0m)=1 |
| FEATURE | `F40` | RealFBX_RappaVsHanya_RetargetParity_7MixamoAnims | **PASS** | 112.07 | RealFBX(Hanya=233,Rappa=294,LU=Shoulder_L[287],RU=Shoulder_R[288]), Anims=7/7, WorstLimbDiff=3.24deg(<12), NaN=0 |
| FEATURE | `F41` | BatchAnimImport_7RealMixamoFBX_SmartStemNaming | **PASS** | 69.45 | RealMixamo7(Imp=7/7,Fail=0,MinTracks=58,CleanStem=1,ReImportSkip=7/7) |
| FEATURE | `F42` | SubMeshDetacher_RealFBX_RappaWeaponDetach_StandaloneActor | **PASS** | 26.63 | RappaPart='Rappa_00_Mat_Hair'(SubMeshes=8,DetVerts=13521/116427,Tris=4507,ZeroSkin=1,PivErr=3.0e-08,NaN=0) |
| FEATURE | `F43` | PhysicsLab_CharacterBonePhysics_WindAzimuthReversal_Response | **PASS** | 2.63 | Wind+X(dx=0.038m,defl=13.0deg), Wind-X(dx=-0.038m,defl=13.0deg), Reversed=1 |
| FEATURE | `F44` | BehaviorSync_LitClay_NeutralGrey_3PointStudioLighting | **PASS** | 0.00 | ClayFront=0.82, Side=0.69, Back=0.73, ChromaDiff=0.006(<0.08)=1 |
| FEATURE | `F45` | AddComponentDrawer_NoShrink_TopEdgeFlip_MinVisibleRows | **PASS** | 0.00 | BottomAbove(ListH=342px,Rows=15)=1, TopFlip=1, HD720(ListH=342px)=1 |
| FEATURE | `F46` | CustomLayers_SceneCulling_SafeDeleteFallback_JoltMatrix | **PASS** | 3.47 | Custom(L8,L9), SoloVis=1/3, Restored=3/3, JoltMatrixSync=1, DelFallback=1 |
| FEATURE | `F47` | LivePiP_SceneParity_CSMShadowProj_LayerMask_SkinSlots | **PASS** | 0.02 | WorldXform=1, LayerFilter(Def=1,Hid=1)=1, SkyParity=1 |
| FEATURE | `F48` | CustomShaderCreator_DiskCRUD_And_RTMultiBouncePersistence | **PASS** | 6.84 | LibCRUD=1, DiskReload=1, Del=1, Bounces(4/8/3)=1, RTReflSPV(53976B)=1 |
| FEATURE | `F49` | BlenderActionAuthoring_DistinctMultiClips_AutoIKKeyframes | **PASS** | 0.21 | WaveUpZ=1.10m, ReachDownZ=0.69m, Delta=0.41m(>0.25)=1, Keys=2, RemKey=1 |
| FEATURE | `F50` | RealFBX_Rappa_AlwaysLiveScarfHairPhysics_FastRun_HipHop | **PASS** | 449.53 | RealRappa(Bones=294,Caps=16,Hair=68,Cloth=67), ScarfSwing=83.8deg(>12), HairSwing=82.6deg(>8), Clip=0.0005m(<1mm), NaN=0 |
| FEATURE | `F51` | RealFBX_Rappa_IdleCalm_Vs_FastRunFluid_ZeroSideEjection | **PASS** | 341.36 | RealRappa Idle(avg=1.33<6,p95=5.5<16,dF=0.10)=1, Run(avg=17.64,pk=60.5<90,ratio=13.3x)=1 |
| FEATURE | `F52` | RealFBX_Rappa_ChestAndThigh_SoftTissue_FastRun_ZeroRibClip | **PASS** | 285.38 | RealRappa(C=4,T=2) Idle(0.45/0.16mm)=1, Run(C=4.9mm,T=3.9mm)=1, InY=-1.03mm(>=-3.1)=1, NaN=0 |
| FEATURE | `F53` | EditModel_10MixedOps_10xUndo_10xRedo_ExactPoseKeysSubMesh | **PASS** | 0.34 | Ops10=1, Undo10(Err=0.0e+00<1e-6,Keys=0,Part2=Vis)=1, Redo10(Clips=2,Keys=2,Part2=Rem)=1 |
| FEATURE | `F54` | FullBodyReachCascade_OverReach65cm_ClavicleSpineHips_PinnedFeet | **PASS** | 0.06 | Clav=12.7deg(>6), Spine=21.5deg(>8), Hips=0.18m, Elbow(tw=0.0,hyp=0.0), LenErr=1.8e-07, FeetErr=(0.0000,0.0000) |
| FEATURE | `F55` | ScaleInvariantRetarget_MultiScale_ZeroFloorPlunge_ZeroSpire | **PASS** | 19.37 | 100x(st=1.12,minZ=-0.04)=1, Micro(st=1.12,minZ=-0.04)=1, Std(st=1.12)=1, RealAnastasya[-0.01,1.49]=1 |
| FEATURE | `F56` | ScaleSafeSpringBone_3Scales_PostCollisionCap_Zero179Flip | **PASS** | 167.74 | Micro(I=0.0,S=11.5)=1, Std(I=0.0,S=11.1)=1, 100x(I=0.0,S=11.1)=1, RealHoyoIdle=25.5deg(<=30)=1 |
| FEATURE | `F57` | RelaxedPhysics_PoseFidelity_SubtleSoftTissue_OffVsRelaxedVsDynamic | **PASS** | 325.24 | RealRappa Off=0.00deg | RelIdle=1.29(<=5) | RelRun=17.2<Dyn=24.2 | Soft(C=5.0<=8.5,T=3.7<=5.5) |
| FEATURE | `F58` | FullProjectSceneRoundTrip_AnimClips_SkeletonRehydrate_CMeshSidecar_ZeroDataLoss | **PASS** | 55.43 | Save=1 Load=1 SkelRehyd=1 CMesh=1 AnimLib=1(clips=2,boneTr=23) World=1 |
| FEATURE | `F59` | RealGltf_EndfieldYvonne_AutoNormalize_SubMeshes_NormalMaps_FrustumVisible | **PASS** | 42.17 | RealEndfield Raw=6848m->1.75m(minZ=0.000) | Subs=8 Tris=77833 | Alb=8 Nrm=5 Guard=1 | Frustum=1 |
| FEATURE | `F60` | RealBlend_Fleurdelys_Blender42_SDNA_8SubMeshes_PackedPNGs | **PASS** | 323.96 | RealFleurdelys v402 | Tris=85292 | Subs=8 | PackedPNG(Alb=8/8,Nrm=4/4) | H=2.91m | Parse=301.2ms | NaN=0 |
| FEATURE | `F61` | RealBlend_Fleurdelys_306Bones_100PctSkin_15of15Avatar_ShapeKeys_AnimPhysics | **PASS** | 509.03 | Fleurdelys Bones=306 Skinned=66172/66172(Bad=0) Morphs=86 Avatar=15/15 PhysB=84 Idle=1.2deg Run=12.7deg |

