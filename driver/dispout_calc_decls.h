// dispout_calc_decls.h：dispout_calc.c 与 dispout_calc_*.c 里非 static 函数的原型。
// 文档：DSP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 由 tools/gen-disp-calc-decls.py 生成，不手改：改了定义的签名或增删函数之后重跑它（--check 只核对）。
// 只由 dispout_calc.h 在 _NTDDK_ || RKG_DISP_CALC_PROTOTYPES 段里包含，原型用到的类型都定义在包含点之前，
// 不单独包含本头。dispout_wb.h 已声明的名字（RkgDispCalcWb*）不在这里重复。用途与约束写在各定义之前。
#ifndef DISPOUT_CALC_DECLS_H
#define DISPOUT_CALC_DECLS_H

// ---- driver/dispout_calc.c ----
uint32_t RkgDispCalcIntEnable(uint32_t Bits);
uint32_t RkgDispCalcIntClear(uint32_t Bits);
uint32_t RkgDispCalcIntMask(uint32_t Bits);
uint32_t RkgDispCalcVpIntOff(uint32_t Vp, uint32_t Reg);
uint32_t RkgDispCalcSysIrqClaim(uint32_t Sys0, uint32_t Sys1);
uint32_t RkgDispCalcContextWanted(uint32_t GpuDisplay, uint32_t Vop2Irq);
uint32_t RkgDispCalcIrqSetup(uint32_t HasContext, uint32_t Vop2Mapped);
uint32_t RkgDispCalcIrqInitEnable(uint32_t Prev);
uint32_t RkgDispCalcIrqRearmPorts(uint32_t Mirror);
uint32_t RkgDispCalcIrqPortAct(uint32_t Prev, uint32_t New, uint32_t Port);
uint32_t RkgDispCalcVsyncTargets(uint32_t TargetMask, uint32_t *Out, uint32_t Max);
uint32_t RkgDispCalcFlipTargets(uint32_t TargetMask);
uint32_t RkgDispCalcFlipWriteTargets(uint32_t TargetMask, uint32_t Ready);
uint32_t RkgDispCalcFlipConfirmed(uint32_t Needed, int32_t Tag, int32_t Commit, int32_t Latch0, int32_t Latch1);
uint32_t RkgDispCalcVsyncOffTargets(uint32_t PowerOffMask, uint32_t Mask0, uint32_t Mask1, uint32_t Ready);
uint32_t RkgDispCalcSourceCount(uint32_t PortMask, uint32_t FwScanUsable);
uint32_t RkgDispCalcSourceRange(uint32_t PortMask, uint32_t FwScanUsable, uint32_t SourceId, uint32_t *First,
                                uint32_t *Count);
uint32_t RkgDispCalcChildTable(uint32_t PortMask, RKG_DISP_CHILD_DESC *Out, uint32_t Max);
uint32_t RkgDispCalcConnDescSeq(uint32_t Offset, uint32_t CurSeq, uint32_t *Saved);
uint32_t RkgDispCalcChildUidValid(uint32_t PortMask, uint32_t Uid);
uint32_t RkgDispCalcTgtIsHdmiPort(uint32_t Tgt);
uint32_t RkgDispCalcDpTargetState(uint32_t PortMask, uint32_t Connected);
const char *RkgDispCalcDpTargetStateName(uint32_t State);
uint32_t RkgDispCalcPathAllowed(uint32_t Source, uint32_t Target);
uint32_t RkgDispCalcTopologyValid(const RKG_DISP_PATH_PAIR *Paths, uint32_t Count);
uint32_t RkgDispCalcRecommendPaths(uint32_t PortMask, uint32_t ConnectedMask, RKG_DISP_REC_PATH *Out, uint32_t Max);
uint32_t RkgDispCalcCloneDpModeSame(const RKG_DISP_PATH_PAIR *Paths, const RKG_DISP_SIGNAL_KEY *Keys, uint32_t Count,
                                    uint32_t *BadA, uint32_t *BadB);
uint32_t RkgDispCalcCommitSource(uint32_t Status, uint64_t NumPaths);
uint32_t RkgDispCalcMaskFeeds(const uint32_t *Masks, uint32_t SrcCount, uint32_t *Feed, uint32_t Max);
uint32_t RkgDispCalcPrimaryTarget(const uint32_t *Imp, const uint32_t *Tgt, uint32_t Count);
uint32_t RkgDispCalcModeValid(const RKG_DISP_MODE_DESC *Mode);
uint32_t RkgDispCalcModeTable(const RKG_DISP_MODE_DESC *Modes, uint32_t Count, RKG_DISP_MODE_DESC *Out, uint32_t Max);
uint32_t RkgDispCalcPrimaryPitch(uint32_t Width);
void RkgDispCalcModeFallback(RKG_DISP_MODE_DESC *Out);
uint32_t RkgDispCalcDeskMstOff(uint32_t Port, uint32_t DeskWin);
uint32_t RkgDispCalcBindWindow(uint32_t Port, uint32_t Requested, uint32_t DeskWin);
uint32_t RkgDispCalcBaseWriteTableLayout(uint32_t Port, uint32_t DeskWin, uint32_t Layout, uint64_t Pa,
                                         RKG_DISP_BASE_WRITE *Out, uint32_t Max);
uint32_t RkgDispCalcBaseWriteTable(uint32_t Port, uint32_t DeskWin, uint64_t Pa, RKG_DISP_BASE_WRITE *Out,
                                   uint32_t Max);
uint32_t RkgDispCalcDeskWriteWhy(uint32_t Port, uint32_t DeskWin, uint32_t Layout, uint64_t Pa,
                                 RKG_DISP_WRITE_WHY *Why);
uint32_t RkgDispCalcBaseRead(const RKG_DISP_MMIO *Mmio, void *Ctx, uint32_t Port, uint32_t DeskWin, uint32_t *CfgDone);
uint32_t RkgDispCalcVop2CacheSlot(uint32_t Off);
uint64_t RkgDispCalcVop2CacheEntry(uint32_t Val);
uint32_t RkgDispCalcVop2CacheHit(uint64_t Entry, uint32_t *Val);
uint32_t RkgDispCalcVop2Masked(uint32_t Cur, uint32_t Mask, uint32_t Val);
uint32_t RkgDispCalcScanAddrUsable(uint64_t Pa);
uint32_t RkgDispCalcPaRangeOverlaps(uint64_t Pa, uint64_t Bytes, uint64_t Base, uint64_t Len);
uint64_t RkgDispCalcFlipSpan(uint32_t Width, uint32_t Height, uint32_t Pitch);
uint32_t RkgDispCalcAfbcPitch(uint32_t Width);
uint64_t RkgDispCalcAfbcTotal(uint32_t Width, uint32_t Height);
uint64_t RkgDispCalcFlipSpanLayout(uint32_t Width, uint32_t Height, uint32_t Pitch, uint32_t Layout);
uint32_t RkgDispCalcApCheck(const RKG_DISP_AP_CHK *In, uint32_t *Form);
uint32_t RkgDispCalcFlipSeg(uint32_t Ready);
uint32_t RkgDispCalcFlipRefuse(const RKG_DISP_FLIP_REFUSE_IN *In, RKG_DISP_FLIP_REFUSE *Out);
uint32_t RkgDispCalcFlipBranch(const RKG_DISP_FLIP_BRANCH_IN *In, RKG_DISP_FLIP_BRANCH *Out);
uint32_t RkgDispCalcFlipInject(uint32_t Switch, uint32_t Path, uint32_t Shadow, uint32_t Issued, uint32_t Done);
uint32_t RkgDispCalcFlipInjectSlow(uint32_t Switch, uint32_t OldUsable, uint32_t Done);
uint32_t RkgDispCalcFlipRefuseApply(const RKG_DISP_FLIP_REFUSE *Plan, int32_t CommitSeq, RKG_DISP_FLIP_RECORD *Rec);
uint32_t RkgDispCalcFlipAcceptPlan(uint64_t Pa, uint64_t PresentId, uint32_t Targets, RKG_DISP_FLIP_REFUSE *Plan);
const char *RkgDispCalcFlipWroteName(uint32_t Wrote);
const char *RkgDispCalcFlipRefuseName(uint32_t Report);
uint32_t RkgDispCalcVtTotal(uint32_t VtTotalVsEnd);
uint32_t RkgDispCalcScanActive(uint32_t VactStEnd, uint32_t Interlaced);
uint32_t RkgDispCalcScanActiveStart(uint32_t VactStEnd);
uint32_t RkgDispCalcScanTarget(uint32_t Target, uint32_t Reported, uint32_t Port0TakenOver, uint32_t Port1Lit,
                               uint32_t DpLit);
uint32_t RkgDispCalcScanLine(const RKG_DISP_SCAN_DESC *Scan, uint32_t ActiveStart, uint32_t *ScanLine,
                             uint32_t *InVerticalBlank);
uint32_t RkgDispCalcScanLineVcnt(const RKG_DISP_SCAN_VCNT_VIEW *View, uint32_t Vcnt, uint32_t *ScanLine,
                                 uint32_t *InVerticalBlank);
uint32_t RkgDispCalcScanLogDue(uint64_t Last100ns, uint64_t Now100ns);
uint32_t RkgDispCalcMpoCheck(uint32_t Source, uint32_t PlaneCount, uint32_t LayerIndex, uint32_t Enabled);
uint32_t RkgDispCalcMpo3Check(uint32_t Source, uint32_t PlaneCount, uint32_t PlaneNull, uint32_t LayerIndex,
                              uint32_t Enabled, uint32_t ContextCount, uint32_t ContextNull);
uint32_t RkgDispCalcVsyncKindEx(uint32_t CapsOn, uint64_t ScanPresentId, uint64_t PendingPa, uint64_t PendingPresentId,
                                uint32_t HwfqDeclared, uint32_t HwfqLogBuf);
uint32_t RkgDispCalcVsyncKind(uint32_t CapsOn, uint64_t ScanPresentId, uint64_t PendingPa, uint64_t PendingPresentId);
uint32_t RkgDispCalcMpoProbeExit(uint32_t Mpo, uint32_t TimeoutResets, uint32_t Exited);
uint32_t RkgDispCalcSegFlags(uint32_t BaseFlags, uint32_t GpuDisplay);
uint32_t RkgDispCalcDirectFlipMode(const RKG_DISP_MODE_DESC *Mode);
uint32_t RkgDispCalcRefreshHz(uint64_t Period100ns);
void RkgDispCalcSignalFallback(uint32_t *HTotal, uint32_t *VTotal, uint32_t *HActive, uint32_t *VActive,
                               uint32_t *VSyncHz, uint32_t *HSyncHz, uint32_t *PixelRateHz, uint32_t *Interlaced);
uint32_t RkgDispCalcSignalFromTiming(uint32_t HTotalHsEnd, uint32_t HactStEnd, uint32_t VTotalVsEnd, uint32_t VactStEnd,
                                     uint32_t DspCtrl, uint32_t RefreshHz, uint32_t *HTotal, uint32_t *VTotal,
                                     uint32_t *HActive, uint32_t *VActive, uint32_t *VSyncHz, uint32_t *HSyncHz,
                                     uint32_t *PixelRateHz, uint32_t *Interlaced);
uint32_t RkgDispCalcOptHasWord(const uint16_t *Opts, uint32_t Chars, const char *Word);
uint32_t RkgDispCalcSwitchAtLoad(const uint16_t *Opts, uint32_t Chars, const char *Marker, uint32_t RegGpuDisplay,
                                 uint32_t *FromBoot);
uint32_t RkgDispCalcPresentClass(uint32_t Flags);
uint32_t RkgDispCalcBltRect(const RKG_DISP_BLT_RECT *Src, const RKG_DISP_BLT_RECT *Dst, uint32_t SrcWidth,
                            uint32_t SrcHeight, uint32_t DstWidth, uint32_t DstHeight, RKG_DISP_BLT_RECT *Clip);
uint32_t RkgDispCalcBltRow(uint32_t *Dst, const uint32_t *Src, uint32_t WidthPixels);
uint64_t RkgDispCalcFillRect(uint32_t *Dst, uint32_t DstPitchBytes, uint32_t WidthPixels, uint32_t Height,
                             uint32_t Color);
uint32_t RkgDispCalcBltItems(uint32_t Blt, uint32_t NumSrc, uint32_t NumDst);
uint32_t RkgDispCalcBltSysMapPage(uint64_t Pa, uint64_t PageSize, uint64_t OaLimit, uint32_t InRam);
uint32_t RkgDispCalcBltSysMapPageMoved(uint64_t Walked, uint64_t Now, uint64_t PageSize);
uint32_t RkgDispCalcBltLayoutOk(uint32_t Layout);
uint32_t RkgDispCalcBsClip(uint32_t SrcWidth, uint32_t SrcHeight, uint32_t SrcStride, uint32_t PosX, uint32_t PosY,
                           uint32_t DstWidth, uint32_t DstHeight, uint32_t DstPitch, uint32_t *CopyX, uint32_t *CopyY,
                           uint32_t *CopyW, uint32_t *CopyH);
uint32_t RkgDispCalcBsPick(uint32_t Target, const RKG_DISP_BS_TGT *Tgt, RKG_DISP_BS_PICK *Out);
uint32_t RkgDispCalcBsBufSize(const RKG_DISP_BS_MODE *Modes, uint32_t Count, uint32_t *Bytes, uint32_t *Pages);
uint32_t RkgDispCalcBsPlan(uint32_t LatchWidth, uint32_t LatchHeight, uint32_t PortWidth, uint32_t PortHeight,
                           RKG_DISP_BS_PLAN *Out);
uint32_t RkgDispCalcVpPortParam(uint32_t Port, RKG_DISP_VP_PORT_PARAM *Out);
uint32_t RkgDispCalcBgOvlDly(uint32_t PortMux, uint32_t NrMixers);
uint32_t RkgDispCalcBgDly(uint32_t PreScanMaxDly, uint32_t BgOvlDly);
uint32_t RkgDispCalcPreScanHtiming(uint32_t BgDly, uint32_t HDisplay, uint32_t HSyncLen);
uint32_t RkgDispCalcPostRegion(const RKG_DISP_EDID_MODE *Mode, uint32_t *PostHact, uint32_t *PostVact,
                               uint32_t *PostVactF1);
uint32_t RkgDispCalcLineFlag(uint32_t PostVact, uint32_t PostVactF1);
uint32_t RkgDispCalcVpTiming(uint32_t Port, const RKG_DISP_EDID_MODE *Mode, uint32_t BgOvlDly, RKG_DISP_BASE_WRITE *Out,
                             uint32_t Max, uint32_t *BgDly, uint32_t *Polarity);
uint32_t RkgDispCalcDpVpTiming(const RKG_DISP_EDID_MODE *Mode, uint32_t BgOvlDly, RKG_DISP_BASE_WRITE *Out,
                               uint32_t Max, uint32_t *BgDly, uint32_t *Polarity);
uint32_t RkgDispCalcDpIfEn(uint32_t IfEn, uint32_t On);
uint32_t RkgDispCalcFwDpIfClear(uint32_t DspIfEn, uint32_t *IfEn, uint32_t *CfgDone);
uint32_t RkgDispCalcDpIfPol(uint32_t IfPol, uint32_t HSyncPositive, uint32_t VSyncPositive);
uint32_t RkgDispCalcDpPostWrites(const RKG_DISP_EDID_MODE *Mode, uint32_t BgDly, RKG_DISP_WIN_WRITE *Out, uint32_t Max);
void RkgDispCalcDpSetFailure(uint32_t Step, RKG_DISP_DPSET_FAIL *Out);
uint32_t RkgDispCalcPathRotation(uint32_t Rotation, uint32_t *Degrees);
uint32_t RkgDispCalcRotationPinned(uint32_t Rotation);
uint32_t RkgDispCalcCloneRotCheck(uint32_t RotA, uint32_t RotB);
uint32_t RkgDispCalcCloneRotSupport(uint32_t PartnerRot);
uint32_t RkgDispCalcRotateSize(uint32_t Width, uint32_t Height, uint32_t Degrees, uint32_t *OutWidth,
                               uint32_t *OutHeight);
uint32_t RkgDispCalcRotationCheck(uint32_t Rotation, uint32_t SrcWidth, uint32_t SrcHeight, uint32_t TgtWidth,
                                  uint32_t TgtHeight);
uint32_t RkgDispCalcPathFieldCheck(uint32_t GammaType, uint32_t Scaling, uint32_t Rotation, uint32_t ColorBasis,
                                   uint32_t Matrix, uint32_t *Degrees);
uint32_t RkgDispCalcLayerWindow(uint32_t Window, RKG_DISP_LAYER_WIN *Out);
uint32_t RkgDispCalcClusterWinOfOff(uint32_t Off, uint32_t *Window);
uint32_t RkgDispCalcLayerPortMux(uint32_t PortSel, uint32_t Port);
uint32_t RkgDispCalcOvlCtrlLayerSel(uint32_t OvlCtrl, uint32_t Vp);
uint32_t RkgDispCalcVpSlots(uint32_t PortSel, uint32_t Vp, uint32_t *First, uint32_t *Last);
uint32_t RkgDispCalcLayerSlotRange(uint32_t PortSel, uint32_t Port, uint32_t *FirstSlot, uint32_t *LastSlot);
uint32_t RkgDispCalcLayerFindSlot(uint32_t LayerSel, uint32_t FirstSlot, uint32_t LastSlot, uint32_t LayerSelId,
                                  uint32_t *Slot);
uint32_t RkgDispCalcLayerOwner(uint32_t PortSel, uint32_t PortOffset);
uint32_t RkgDispCalcLayerWinOwner(uint32_t PortSel, uint32_t Window);
uint32_t RkgDispCalcCluster0MovePlan(const RKG_DISP_CL0_IN *In, RKG_DISP_CL0_PLAN *Out);
const char *RkgDispCalcCluster0MoveName(uint32_t Result);
uint32_t RkgDispCalcTarget2Topology(const RKG_DISP_TGT2_TOPO_IN *In);
const char *RkgDispCalcTarget2TopologyName(uint32_t Result);
uint32_t RkgDispCalcLayerPlan(const RKG_DISP_LAYER_BIND *Bind, RKG_DISP_LAYER_PLAN *Out);
uint32_t RkgDispCalcScaleFactor(uint32_t Mode, uint32_t Src, uint32_t Dst);
uint32_t RkgDispCalcMpoPathMap(const RKG_DISP_MPO_PATH_IN *In, RKG_DISP_MPO_PATH_OUT *Out);
const char *RkgDispCalcMpoPathName(uint32_t Result);
uint32_t RkgDispCalcMpoCloneReject(uint32_t TargetMask, uint32_t Overlay);
const char *RkgDispCalcMpoCloneTargetsName(uint32_t TargetMask);
uint32_t RkgDispCalcMpoDpOnlySource(uint32_t Source, uint32_t TargetMask);
uint32_t RkgDispCalcMpoDpTargetReject(uint32_t Source, uint32_t TargetMask, uint32_t SrcPlanes, uint32_t LayerIndex);
const char *RkgDispCalcMpoDpTargetRejectWhy(uint32_t Result);
uint32_t RkgDispCalcMpoDpPrimaryCheck(uint32_t Source, uint32_t ModeWidth, uint32_t ModeHeight,
                                      uint32_t OutputColorSpace, const RKG_DISP_MPO_PLANE_IN *P,
                                      RKG_DISP_MPO_CHECK3 *Out);
uint32_t RkgDispCalcScalePlan(uint32_t WinClass, uint32_t Scaling, uint32_t SrcW, uint32_t SrcH, uint32_t DstW,
                              uint32_t DstH, RKG_DISP_SCALE_PLAN *Out);
const char *RkgDispCalcScaleName(uint32_t Result);
uint32_t RkgDispCalcScaleSupport(uint32_t WinClass, uint32_t SrcW, uint32_t SrcH, uint32_t DstW, uint32_t DstH);
uint32_t RkgDispCalcScalingPinned(uint32_t Scaling);
uint32_t RkgDispCalcPathPairOk(uint32_t WinClass, uint32_t Scaling, uint32_t SrcW, uint32_t SrcH, uint32_t DstW,
                               uint32_t DstH);
uint32_t RkgDispCalcPathSideFits(uint32_t WinClass, uint32_t Scaling, uint32_t IsSource, uint32_t W, uint32_t H,
                                 const RKG_DISP_MODE_DESC *Other, uint32_t OtherCount, uint32_t PinW, uint32_t PinH);
uint32_t RkgDispCalcPathFilter(uint32_t WinClass, uint32_t Scaling, uint32_t IsSource, const RKG_DISP_MODE_DESC *In,
                               uint32_t Count, const RKG_DISP_MODE_DESC *Other, uint32_t OtherCount, uint32_t PinW,
                               uint32_t PinH, RKG_DISP_MODE_DESC *Out, uint32_t *KeepIdx, uint32_t Max);
uint32_t RkgDispCalcScaleSupportSets(uint32_t WinClass, uint32_t SrcW, uint32_t SrcH, const RKG_DISP_MODE_DESC *Src,
                                     uint32_t SrcCount, uint32_t DstW, uint32_t DstH, const RKG_DISP_MODE_DESC *Dst,
                                     uint32_t DstCount);
uint32_t RkgDispCalcCloneSrcBound(const RKG_DISP_MODE_DESC *T0, uint32_t N0, const RKG_DISP_MODE_DESC *T1, uint32_t N1,
                                  uint32_t *W, uint32_t *H);
uint32_t RkgDispCalcCloneSrcModesPinned(const RKG_DISP_MODE_DESC *T0, uint32_t N0, const RKG_DISP_MODE_DESC *T1,
                                        uint32_t N1, uint32_t WinClass0, uint32_t WinClass1, uint32_t Scaling0,
                                        uint32_t Scaling1, uint32_t Pin0W, uint32_t Pin0H, uint32_t Pin1W,
                                        uint32_t Pin1H, RKG_DISP_MODE_DESC *Out, uint32_t Max,
                                        RKG_DISP_CLONE_SRC_DROP *Drop, uint32_t DropMax, uint32_t *DropCount);
uint32_t RkgDispCalcScaleWinClass(uint32_t Window);
uint32_t RkgDispCalcPathScale(uint32_t Scaling, uint32_t WinClass, uint32_t SrcW, uint32_t SrcH, uint32_t DstW,
                              uint32_t DstH, RKG_DISP_SCALE_PLAN *Plan, uint32_t *UseScaling);
const char *RkgDispCalcPathScaleName(uint32_t Result);
void RkgDispCalcGeomIdentity(uint32_t SrcW, uint32_t SrcH, uint32_t Pitch, RKG_DISP_WIN_GEOM *Geom);
uint32_t RkgDispCalcPort0Geom(uint32_t WinClass, uint32_t Scaling, uint32_t SrcW, uint32_t SrcH, uint32_t Pitch,
                              uint32_t DstW, uint32_t DstH, RKG_DISP_WIN_GEOM *Geom);
uint32_t RkgDispCalcScaleGeomFits(uint32_t WinClass, const RKG_DISP_WIN_GEOM *Geom);
uint32_t RkgDispCalcPort0ChangeKind(uint32_t TimingSame, uint32_t WindowSame);
uint32_t RkgDispCalcPort0GeomSame(const RKG_DISP_WIN_GEOM *A, const RKG_DISP_WIN_GEOM *B);
uint32_t RkgDispCalcPort0Change(uint32_t TimingSame, uint32_t OldSource, uint32_t OldGeomValid,
                                const RKG_DISP_WIN_GEOM *OldGeom, uint32_t NewSource, const RKG_DISP_WIN_GEOM *NewGeom,
                                uint32_t *Why);
const char *RkgDispCalcPort0ChangeWhyName(uint32_t Why);
uint32_t RkgDispCalcLayerGeomPitch(const RKG_DISP_EDID_MODE *Mode, uint32_t BufPitch, uint32_t *Width, uint32_t *Height,
                                   uint32_t *Pitch, uint32_t *HsyncLen, uint32_t *Span);
uint32_t RkgDispCalcLayerGeom(const RKG_DISP_WIN_GEOM *Geom, uint32_t *Span);
uint32_t RkgDispCalcLayerWindowWrites(uint32_t Window, uint64_t Pa, const RKG_DISP_WIN_GEOM *Geom,
                                      RKG_DISP_WIN_WRITE *Out, uint32_t Max);
uint32_t RkgDispCalcLayerWindowWritesFilter(uint32_t Window, uint64_t Pa, const RKG_DISP_WIN_GEOM *Geom,
                                            uint32_t FilterX, RKG_DISP_WIN_WRITE *Out, uint32_t Max);
uint32_t RkgDispCalcLayerBgMix(uint32_t OldMix, uint32_t BgDly);
uint32_t RkgDispCalcPort1Modes(const RKG_DISP_EDID_MODE *In, const uint32_t *PllOk, uint32_t Count,
                               const RKG_DISP_EDID_MODE *Fallback, RKG_DISP_EDID_MODE *Out, uint32_t Max);
uint32_t RkgDispCalcModeSame(const RKG_DISP_EDID_MODE *A, const RKG_DISP_EDID_MODE *B);
uint32_t RkgDispCalcModeHz(const RKG_DISP_EDID_MODE *Mode);
uint32_t RkgDispCalcPort0Table(const RKG_DISP_EDID_MODE *In, const uint32_t *PllOk, uint32_t Count,
                               const RKG_DISP_EDID_MODE *FwMode, RKG_DISP_EDID_MODE *Out, uint32_t Max);
uint64_t RkgDispCalcPort0TableSig(uint32_t Count, uint32_t Usable, uint32_t FirstWidth, uint32_t FirstHeight,
                                  uint32_t FirstClock, uint32_t LinkMaxKhz, uint32_t FwFirst);
uint64_t RkgDispCalcDpTableSig(uint32_t Count, uint32_t Parsed, uint32_t FirstWidth, uint32_t FirstHeight,
                               uint32_t FirstClock, uint32_t Lanes, uint32_t RateKhz);
uint32_t RkgDispCalcSignalFromMode(const RKG_DISP_EDID_MODE *Mode, RKG_DISP_SIGNAL_KEY *Out);
uint32_t RkgDispCalcScanOrderOk(uint32_t ScanLineOrdering);
const char *RkgDispCalcScanOrderName(uint32_t ScanLineOrdering);
uint32_t RkgDispCalcReportSignal(const RKG_DISP_EDID_MODE *Mode, RKG_DISP_REPORT_SIGNAL *Out);
uint32_t RkgDispCalcRefreshSame(uint32_t NumA, uint32_t DenA, uint32_t NumB, uint32_t DenB);
uint32_t RkgDispCalcSignalSame(const RKG_DISP_SIGNAL_KEY *A, const RKG_DISP_SIGNAL_KEY *B);
uint32_t RkgDispCalcModeMatch(const RKG_DISP_EDID_MODE *Modes, uint32_t Count, const RKG_DISP_SIGNAL_KEY *Want,
                              uint32_t Interlaced);
uint32_t RkgDispCalcModeCtaTwin(const RKG_DISP_EDID_MODE *Modes, uint32_t Count, uint32_t Index);
uint32_t RkgDispCalcPort1ReportModes(const RKG_DISP_EDID_MODE *In, uint32_t Count, RKG_DISP_EDID_MODE *Out,
                                     uint32_t Max);
uint32_t RkgDispCalcV0pllPick(uint32_t ClockKhz, RKG_DISP_V0PLL_PICK *Out);
uint32_t RkgDispCalcDpDclk(uint32_t PixelKhz, uint32_t Encoding, uint32_t *DclkKhz, uint32_t *CoreDivLog2,
                           uint32_t *OutDivLog2);
uint32_t RkgDispCalcDpWireFormat(const RKG_DISP_DP_WIRE_IN *In);
void RkgDispCalcDpTimingFromMode(const RKG_DISP_EDID_MODE *Mode, RKG_DP_TIMING *Out);
uint32_t RkgDispCalcDpModeOk(const RKG_DP_TIMING *Timing, uint32_t Lanes, uint32_t MaxRateKhz);
uint32_t RkgDispCalcDpModeOkEx(const RKG_DP_TIMING *Timing, const RKG_DISP_DP_WIRE_IN *In);
const char *RkgDispCalcDpModeWhyName(uint32_t Why);
uint32_t RkgDispCalcDpModes(const RKG_DISP_EDID_MODE *In, uint32_t Count, uint32_t Lanes, uint32_t MaxRateKhz,
                            RKG_DISP_EDID_MODE *Out, uint32_t Max, uint32_t *Reasons);
uint32_t RkgDispCalcDpModesEx(const RKG_DISP_EDID_MODE *In, uint32_t Count, const RKG_DISP_DP_WIRE_IN *Wire,
                              RKG_DISP_EDID_MODE *Out, uint32_t Max, uint32_t *Reasons);
uint32_t RkgDispCalcDpWatchDue(uint32_t Trained, uint32_t SinceMs, uint32_t Seq, uint32_t LastSeq);
uint64_t RkgDispCalcModeMilliHz(const RKG_DISP_EDID_MODE *Mode);
uint32_t RkgDispCalcTargetOrderForSource(uint32_t SrcW, uint32_t SrcH, const RKG_DISP_EDID_MODE *Ref,
                                         RKG_DISP_MODE_DESC *Modes, RKG_DISP_EDID_MODE *Edid, uint32_t Count);
uint32_t RkgDispCalcRefreshInt(uint32_t Num, uint32_t Den);
uint64_t RkgDispCalcRefreshKey(uint32_t Num, uint32_t Den);
uint32_t RkgDispCalcTargetDropForSource(uint32_t SrcW, uint32_t SrcH, const RKG_DISP_EDID_MODE *Pref,
                                        RKG_DISP_MODE_DESC *Modes, RKG_DISP_EDID_MODE *Edid, uint32_t Count,
                                        uint32_t *Dropped);
uint32_t RkgDispCalcPort0FwMode(uint32_t SnapClockKhz, uint32_t TimingValid, uint32_t HTotalHsEnd, uint32_t HactStEnd,
                                uint32_t VTotalVsEnd, uint32_t VactStEnd, uint32_t DspCtrl, RKG_DISP_EDID_MODE *Out);
uint32_t RkgDispCalcPort0KeepFw(const RKG_DISP_EDID_MODE *Want, uint32_t AppliedValid, uint32_t PhyTouched,
                                uint32_t SnapClockKhz, uint32_t TimingValid, uint32_t HTotalHsEnd, uint32_t HactStEnd,
                                uint32_t VTotalVsEnd, uint32_t VactStEnd, uint32_t DspCtrl);
uint32_t RkgDispCalcPort0WireNote(uint32_t AppliedValid, uint32_t KeepFwTiming, uint32_t PowerOff);
uint32_t RkgDispCalcTestCommitFail(uint32_t Switch, uint32_t Port, uint32_t Back);
uint32_t RkgDispCalcTestPowerOnFail(uint32_t Switch, uint32_t Port, uint32_t TryKind);
uint32_t RkgDispCalcPort1NextTry(uint32_t Failed, const RKG_DISP_EDID_MODE *Mode, const RKG_DISP_EDID_MODE *Back,
                                 const RKG_DISP_EDID_MODE *Fallback);
uint32_t RkgDispCalcPort0PowerOnNextTry(uint32_t Failed, const RKG_DISP_EDID_MODE *Mode,
                                        const RKG_DISP_EDID_MODE *Fallback);
uint32_t RkgDispCalcPort1TryResult(uint32_t Lit);
uint32_t RkgDispCalcPort0Back(uint32_t PrevValid, uint32_t PrevIsFw, uint32_t NowValid);
uint32_t RkgDispCalcCommitResult(const uint32_t *Results, uint32_t Count, uint32_t *BackMask);
uint32_t RkgDispCalcCommitFailMask(const uint32_t *Results, uint32_t Count);
uint32_t RkgDispCalcRecoverArm(uint32_t Involved, uint32_t Reapply, uint32_t Hold, uint32_t Sampled, uint32_t *GiveUp,
                               uint32_t *Held, uint32_t *NoHpd);
uint32_t RkgDispCalcRecoverHold(uint32_t Hold, uint32_t GiveUp, uint32_t Put, uint32_t Replug);
uint32_t RkgDispCalcRecoverSwitch(uint32_t Switch, uint32_t ReapplyMask, uint32_t ModeMask, uint32_t *Consumed);
uint32_t RkgDispCalcRecoverFed(uint32_t Feed, uint32_t SrcCount, uint32_t Hidden);
uint32_t RkgDispCalcRecoverStart(uint32_t SinceFailMs, uint32_t HasSource, uint32_t Plugged);
uint32_t RkgDispCalcPort1DiscAct(uint32_t Pending, uint32_t AgeMs, uint32_t DdiInFlight, uint32_t RecoverArmed,
                                 uint32_t FakeLeft, uint32_t Plugged, uint32_t Connected);
uint32_t RkgDispCalcPort1BindCheckScale(uint32_t SrcWidth, uint32_t SrcHeight, uint32_t SrcPitch, uint32_t Scaling,
                                        uint32_t WinClass, const RKG_DISP_EDID_MODE *Applied, RKG_DISP_WIN_GEOM *Geom,
                                        uint32_t *Len, uint32_t *Span, uint32_t *ScaleResult);
void RkgDispCalcSnapCtmSet(uint32_t On);
uint32_t RkgDispCalcSnapItemCount(void);
uint32_t RkgDispCalcSnapItem(uint32_t Index, RKG_DISP_SNAP_ITEM *Out);
uint32_t RkgDispCalcSnapFind(uint32_t Block, uint32_t Slot, RKG_DISP_SNAP_ITEM *Out);
uint32_t RkgDispCalcSnapRestoreItem(uint32_t Index, RKG_DISP_SNAP_ITEM *Out);
uint32_t RkgDispCalcSnapBlockCount(uint32_t Block);
uint32_t RkgDispCalcSnapCommitAfter(uint32_t RestoreIndex);
uint32_t RkgDispCalcSnapMerge(uint32_t Cur, uint32_t Saved, uint32_t Mask);
uint32_t RkgDispCalcSnapRestoreWrites(uint32_t RestoreIndex);
uint32_t RkgDispCalcSnapRestoreRelock(uint32_t PhyTouched);
uint32_t RkgDispCalcPort0PhyTouchedNext(uint32_t Touched, uint32_t PhyWritten, uint32_t RelockOk);
uint32_t RkgDispCalcPort0SnapClockKhz(uint32_t TimingValid, uint32_t HTotalHsEnd, uint32_t HactStEnd,
                                      uint32_t VTotalVsEnd, uint32_t VactStEnd, uint32_t DspCtrl, uint32_t RefreshHz);
uint32_t RkgDispCalcPort0SnapClockConfirm(uint32_t ClockKhz, const RKG_DISP_PHY_ROPLL *Cfg, RKG_DISP_PHY_WRITE *Scratch,
                                          uint32_t ScratchMax, const uint32_t *Got, uint32_t GotMask, uint32_t *Want,
                                          uint32_t *BadMask);
uint32_t RkgDispCalcPort0NoClock(uint32_t RelockKhz, uint32_t *Count);
uint32_t RkgDispCalcPort0PhyLive(uint32_t GrfRead, uint32_t GrfCon0, uint32_t Mode8, uint32_t Pcg, uint32_t RateKhz,
                                 uint32_t *Why);
const char *RkgDispCalcPort0PhyLiveName(uint32_t Why);
const char *RkgDispCalcPort0SnapPhyName(uint32_t Verdict);
uint32_t RkgDispCalcPort0SnapClock(uint32_t ItemsComplete, uint32_t K, uint32_t ExactK, uint32_t Alt, uint32_t ExactAlt,
                                   uint32_t R, uint32_t ExactR, uint32_t Live, uint32_t KHasPll, uint32_t RHasPll,
                                   RKG_DISP_P0_SNAPCLK *Out);
uint32_t RkgDispCalcHdmi0Access(uint32_t Off, uint32_t Write);
const char *RkgDispCalcHdmi0AccessName(uint32_t Reason);
uint32_t RkgDispCalcHdmiDiagWindow(uint32_t Off, uint32_t Count);
const char *RkgDispCalcHdmiDiagWindowName(uint32_t Reason);
uint32_t RkgDispCalcHdmiQpCmuClocksOn(uint32_t Cmu);
uint32_t RkgDispCalcHdmiQpLinkClockOn(uint32_t Cmu);
uint32_t RkgDispCalcLinkStateFromSnapClock(uint32_t SnapClockKhz);
uint32_t RkgDispCalcPort0ScdcWatch(uint32_t FirstPortModeset, uint32_t Port0ScdcWatch);
uint32_t RkgDispCalcScdcWatchSkip(uint32_t Port, uint32_t FirstPortModeset, uint32_t HasEdid, uint32_t ScdcPresent);
uint32_t RkgDispCalcDdcIctrl0(uint32_t Old, uint32_t Slave7, uint32_t Reg, uint32_t Op);
uint32_t RkgDispCalcDdcSclConfig(uint32_t RefclkHz, uint32_t HighNs, uint32_t LowNs);
uint32_t RkgDispCalcDdcStartActs(uint32_t Ready, uint32_t NoFlush);
uint32_t RkgDispCalcDdcByteActs(uint32_t Status, uint32_t NoFlush);
uint32_t RkgDispCalcDdcWaitStep(uint32_t ElapsedUs);
uint32_t RkgDispCalcDdcReadyNext(uint32_t Ready, uint32_t Event);
char RkgDispCalcDdcFailLevel(uint32_t CallerLogs, uint32_t Diag, uint32_t Why, uint32_t *ErrSeen);
char RkgDispCalcScdcWatchFailLevel(uint32_t Why, uint32_t InGrace, uint32_t *ErrSeen);
uint32_t RkgDispCalcScdcWatchHold(uint32_t Why, uint32_t InGrace, const uint32_t *ErrSeen);
char RkgDispCalcScdcWatchHeldLevel(uint32_t Why, uint32_t HpdLow, uint32_t *ErrSeen);
uint32_t RkgDispCalcLinkPlan(uint32_t PixelKhz, uint32_t Bpc, uint32_t HasEdid, uint32_t LinkMaxKhz,
                             uint32_t ScdcPresent, uint32_t SwitchMaxKhz, RKG_DISP_LINK_PLAN *Out);
uint32_t RkgDispCalcLinkPlanWire(uint32_t PixelKhz, uint32_t Bpc, uint32_t Encoding, uint32_t HasEdid,
                                 uint32_t LinkMaxKhz, uint32_t ScdcPresent, uint32_t SwitchMaxKhz,
                                 RKG_DISP_LINK_PLAN *Out);
const char *RkgDispCalcLinkPlanName(uint32_t Reason);
uint32_t RkgDispCalcScdcTmdsWrite(uint32_t Scramble, uint32_t RatioOnly);
uint32_t RkgDispCalcScdcByteValid(uint32_t Reg, uint32_t Value);
uint32_t RkgDispCalcPort1LinkStateInit(uint32_t SwitchMaxPixelKhz);
uint32_t RkgDispCalcScdcSourceVersion(uint32_t SinkVer);
uint32_t RkgDispCalcScdcHealth(uint32_t TmdsConfig, uint32_t Status21, uint32_t Flags40);
const char *RkgDispCalcScdcHealthName(uint32_t Health);
uint32_t RkgDispCalcLinkSteps(uint32_t State, uint32_t Scramble, uint32_t ScdcPresent, uint32_t HpdHigh);
uint32_t RkgDispCalcLinkOffCmuPlan(uint32_t State, uint32_t ScdcPresent, uint32_t HpdHigh, uint32_t Cmu,
                                   uint32_t *OutSteps);
const char *RkgDispCalcLinkStateName(uint32_t State);
uint32_t RkgDispCalcLinkStateAfterOn(uint32_t Prev, uint32_t Reached);
uint32_t RkgDispCalcEdidFingerprint(const uint8_t *Edid, uint32_t Len);
uint32_t RkgDispCalcPort0EdidChanged(uint32_t SnapEdidHash, uint32_t CurEdidHash, const char **OutWhyName);
uint32_t RkgDispCalcPort0WriteBack(uint32_t SnapClockKhz, uint32_t SnapEdidHash, uint32_t CurEdidHash,
                                   uint32_t CurLinkMaxKhz, uint32_t CurScdcPresent, uint32_t *OutChanged,
                                   uint32_t *OutWriteTiming, uint32_t *OutScramble, uint32_t *OutScdcPresent,
                                   const char **OutWhyName, const char **OutDispName);
uint32_t RkgDispCalcPort0WbLinkPlan(uint32_t WriteTiming, uint32_t SnapClockKhz, uint32_t KeepClockKhz,
                                    uint32_t KeepBits, uint32_t KeepEncoding, uint32_t ScdcPresent,
                                    RKG_DISP_LINK_PLAN *Out);
uint32_t RkgDispCalcPort0WbSteps(uint32_t WriteTiming, uint32_t HasKeep, uint32_t PlanOk, uint32_t PlanScramble,
                                 uint32_t LinkState, uint32_t ScdcPresent, uint32_t *Out, uint32_t Max);
const char *RkgDispCalcPort0WbStepName(uint32_t Step);
uint32_t RkgDispCalcScdcWatchStep(uint32_t State, uint32_t Lit, uint32_t PowerOff, uint32_t Health, uint32_t InGrace,
                                  uint32_t Streak, uint32_t *OutStreak);
uint32_t RkgDispCalcScdcWatchHealth(uint32_t TmdsConfig, uint32_t Status21, uint32_t Flags40);
uint32_t RkgDispCalcScdcRelink(uint32_t Port, uint32_t Step, uint32_t Health, uint32_t After, uint32_t Max,
                               uint32_t CalmBeats, uint32_t *Rewrites, uint32_t *Relinks, uint32_t *Calm);
uint32_t RkgDispCalcScdcRelinkGate(uint32_t Relink, uint32_t TdrHold, uint32_t RewritesBefore, uint32_t *Rewrites,
                                   uint32_t *Relinks);
uint32_t RkgDispCalcDeskEnPlan(uint32_t TdrDesk, uint32_t PlaneOff, uint32_t Visible, uint32_t Path,
                               RKG_DISP_DESKEN_PLAN *Out);
uint32_t RkgDispCalcDpLitPa(uint32_t TdrWas, uint32_t En, uint64_t Pa, uint64_t *LitPa);
const char *RkgDispCalcDeskEnPathName(uint32_t Path);
const char *RkgDispCalcDeskEnName(uint32_t En);
uint32_t RkgDispCalcHpdMasked(uint32_t Raw, uint32_t Mask, uint32_t Port);
uint32_t RkgDispCalcTestBitRising(uint32_t OldMask, uint32_t NewMask, uint32_t Bit);
uint32_t RkgDispCalcEdidTestAccept(uint32_t TypeIsBinary, uint32_t Len, uint32_t ValidateStatus);
const char *RkgDispCalcEdidTestAcceptName(uint32_t Code);
uint32_t RkgDispCalcHpdPorts(uint32_t GpuDisplay, uint32_t PortMask, uint32_t Port0Hotplug);
uint32_t RkgDispCalcHpdLevel(uint32_t SocStatus1, uint32_t Port);
uint32_t RkgDispCalcPort0Reported(uint32_t HpdPorts, uint32_t Connected);
uint32_t RkgDispCalcPort0Connected(uint32_t HpdPorts, uint32_t Connected, uint32_t PowerFailDisc);
uint32_t RkgDispCalcPort0QueryConn(uint32_t HpdPorts, uint32_t Connected, uint32_t PowerFailDisc, uint32_t Port0Hpd);
uint32_t RkgDispCalcPort0Sample(uint32_t Raw, uint32_t Rising, uint32_t Left, uint32_t *NextLeft);
uint32_t RkgDispCalcPort0HpdSteps(uint32_t Connected, uint32_t FirstPortModeset);
uint32_t RkgDispCalcPort0ClockAlt(uint32_t Khz);
uint32_t RkgDispCalcAvmuteSettleMs(uint64_t Elapsed100ns, uint32_t WantMs);
uint32_t RkgDispCalcStopNext(uint32_t Step, uint32_t FirstPortModeset, uint32_t RetryJoined, uint32_t CursorOn);
uint32_t RkgDispCalcPort0FailAction(uint32_t FailedStep);
uint32_t RkgDispCalcModeUndo(uint32_t Port, uint32_t Done);
uint32_t RkgDispCalcCursorPlan(uint32_t PortSel, uint32_t LayerSel, uint32_t Port, uint32_t DeskWin,
                               RKG_DISP_CURSOR_PLAN *Out);
const char *RkgDispCalcCursorPlanName(uint32_t Reason);
uint32_t RkgDispCalcPreScanRebase(uint32_t OldPreScan, uint32_t OldBgDly, uint32_t NewBgDly);
uint32_t RkgDispCalcReadbackMismatch(const uint32_t *Off, const uint32_t *Wrote, const uint32_t *Rb, uint32_t Count);
uint32_t RkgDispCalcPort0ToFw(uint32_t OldFeed, uint32_t NewFeed, uint64_t FwScanPa, const char **Why);
uint64_t RkgDispCalcPort0WinPack(uint32_t Width, uint32_t Height, uint32_t Pitch);
uint32_t RkgDispCalcPort0WinUnpack(uint64_t Win, uint32_t *Width, uint32_t *Height, uint32_t *Pitch);
uint64_t RkgDispCalcPort0WinFromRegs(uint32_t ActInfo, uint32_t Vir);
uint32_t RkgDispCalcPort0ScanPick(uint32_t WinWidth, uint32_t WinHeight, uint32_t WinPitch, uint64_t BufLen,
                                  uint32_t BufPitch, const char **Why);
uint32_t RkgDispCalcPort0LayerFits(uint64_t NewWin, const char **Why);
uint32_t RkgDispCalcPort0LayerEnWrite(uint32_t Window, uint32_t On, RKG_DISP_WIN_WRITE *Out, uint32_t Max);
uint32_t RkgDispCalcWinTableHide(RKG_DISP_WIN_WRITE *W, uint32_t N, uint32_t Window);
uint32_t RkgDispCalcVpStandby(uint32_t DspCtrlLive, uint32_t DspCtrlCached);
uint32_t RkgDispCalcPort0VpHalt(uint32_t Standby, uint32_t PhyTouched, uint32_t PhyResetsReleased);
const char *RkgDispCalcPort0VpHaltName(uint32_t Halt);
uint32_t RkgDispCalcPort0CloseWait(uint32_t Standby, uint32_t WinEnabled);
uint32_t RkgDispCalcPort0FwRecord(uint32_t SnapValid, uint32_t SnapClockKhz, uint32_t PhyTouched, uint32_t PowerOff);
uint32_t RkgDispCalcPort0FwLit(uint32_t FwRecord, uint32_t CmuRead, uint32_t Cmu);
uint32_t RkgDispCalcPort0EdidReadPlan(uint32_t VpLit, uint32_t Prepared, uint32_t PhyResetsReleased, uint32_t SnapValid,
                                      uint32_t FwLit, uint32_t *Why);
const char *RkgDispCalcPort0EdidWhyName(uint32_t Why);
uint32_t RkgDispCalcPort0EdidPlanHpd(uint32_t Plan, uint32_t HpdRead, uint32_t HpdLevel, uint32_t *Why);
uint32_t RkgDispCalcPort0NoSinkLog(uint32_t Count);
const char *RkgDispCalcPort0EdidPlanName(uint32_t Plan);
uint64_t RkgDispCalcQpcAgeMs(uint64_t Then, uint64_t Now);
uint32_t RkgDispCalcScdcGraceStart(uint32_t State, uint32_t PrevState, uint32_t CharRate, uint32_t PrevCharRate);
uint32_t RkgDispCalcScdcGraceActive(uint32_t GraceMs, uint64_t Start100ns, uint64_t Now100ns);
uint32_t RkgDispCalcPort0WaitWarn(uint64_t Ms, uint32_t WarnMs);
uint32_t RkgDispCalcPort0WaitPlan(uint32_t SrcHidden, uint32_t Why, uint64_t Ms, uint32_t WarnMs);
uint32_t RkgDispCalcDeskFlipPlan(const RKG_DISP_DESKFLIP_IN *In, uint32_t *Why);
const char *RkgDispCalcDeskFlipWhyName(uint32_t Why);
uint32_t RkgDispCalcDeskTableNote(int32_t WantSeq, int32_t WrittenSeq, int32_t NotedSeq, uint32_t Warned,
                                  uint64_t AgeMs, uint32_t WarnMs);
uint32_t RkgDispCalcDeskClCtrl1(RKG_DISP_WIN_WRITE *W, uint32_t N, uint32_t Window);
uint32_t RkgDispCalcClAfbcRef(uint32_t Window, uint32_t Width, uint32_t Height, uint32_t Format, uint64_t Modifier,
                              uint32_t Rotation, RKG_DISP_WIN_WRITE *Out, uint32_t Max);
const char *RkgDispCalcClAfbcRefName(uint32_t Index);
uint32_t RkgDispCalcClAfbcRefCheck(const RKG_DISP_WIN_WRITE *Ref, uint32_t RefN, const RKG_DISP_WIN_WRITE *W,
                                   uint32_t N, uint32_t *Bad, uint32_t *Have);
uint32_t RkgDispCalcPort0FwFit(uint64_t Win, uint32_t AppliedValid, uint32_t ActWidth, uint32_t ActHeight,
                               uint32_t ActPitch, uint32_t FwWidth, uint32_t FwHeight, uint32_t FwPitch,
                               const char **Why);
uint32_t RkgDispCalcPort0DeskFwdPlan(uint32_t Takeover, uint32_t Vp2Standby, uint32_t SnapValid, uint32_t ClusterValid,
                                     uint32_t DeskCluster, uint32_t DeskWin, const char **Why);
uint32_t RkgDispCalcPort0DeskTakeoverHow(uint32_t Vp2Idle, uint32_t DeskClosed);
uint32_t RkgDispCalcPort0DeskClosedPlan(uint32_t DeskCluster, uint32_t Takeover, uint32_t SnapValid,
                                        uint32_t ClusterValid, uint32_t DeskWin, uint32_t ClusterPowerOk,
                                        uint32_t ClusterScale, const char **Why);
const char *RkgDispCalcDeskSwName(uint32_t Result);
uint32_t RkgDispCalcPort0DeskRollbackWrites(uint32_t E2CtrlVal, uint32_t E2CtrlMask, RKG_DISP_WIN_WRITE *Out,
                                            uint32_t Max);
uint32_t RkgDispCalcPort0DeskBackWrites(uint32_t LivePa, uint32_t E2CtrlVal, uint32_t E2CtrlMask,
                                        RKG_DISP_WIN_WRITE *Out, uint32_t Max);
uint32_t RkgDispCalcCursorShapeCheck(uint32_t Flags, uint32_t Width, uint32_t Height, uint32_t Pitch,
                                     uint32_t HasPixels, uint32_t *Kind);
uint32_t RkgDispCalcCursorShapeRow(uint32_t Kind, uint32_t Width, uint32_t Height, uint32_t Pitch,
                                   const uint8_t *Pixels, uint32_t Row, uint32_t *Out);
uint32_t RkgDispCalcCursorPlace(int32_t X, int32_t Y, uint32_t ShapeW, uint32_t ShapeH, uint32_t ScreenW,
                                uint32_t ScreenH, RKG_DISP_CURSOR_PLACE *Out);
uint32_t RkgDispCalcCursorPlaceGeom(int32_t X, int32_t Y, uint32_t ShapeW, uint32_t ShapeH,
                                    const RKG_DISP_WIN_GEOM *Geom, RKG_DISP_CURSOR_PLACE *Out);
uint32_t RkgDispCalcCursorWindowOf(uint32_t Port);
uint32_t RkgDispCalcCursorWindowWritesWin(uint32_t Window, uint64_t SlotPa, const RKG_DISP_CURSOR_PLACE *Place,
                                          uint32_t Full, RKG_DISP_WIN_WRITE *Out, uint32_t Max);
uint32_t RkgDispCalcCursorSlotAddr(uint64_t Base, uint32_t Slot, uint32_t Mapped, uint64_t *Addr);
uint32_t RkgDispCalcCursorSlotOk(uint64_t SlotAddr);
uint32_t RkgDispCalcCtmLutIova(uint32_t Port, uint64_t *Iova);
uint32_t RkgDispCalcCursorPorts(uint32_t Source, uint32_t Feed0, uint32_t Feed1, uint32_t Feed2, uint32_t Usable0,
                                uint32_t Usable1, uint32_t Rotation, uint32_t *Ports);
uint32_t RkgDispCalcCursorFreeSlot(uint32_t Slot0, uint32_t Slot1);
const char *RkgDispCalcCursorShapeName(uint32_t Reason);
uint32_t RkgDispCalcCursorGate(uint32_t Bound, uint32_t ShapeOk, uint32_t SrcValid, uint32_t ReqVisible,
                               uint32_t SourceOk, uint32_t Rotated, uint32_t PlaceOk);
const char *RkgDispCalcCursorWinName(uint32_t Why);
uint32_t RkgDispCalcCursorAfterRestore(uint32_t Kind, uint32_t Bound, uint32_t Visible, uint32_t Committed);
uint32_t RkgDispCalcPowerSteps(uint32_t Port, uint32_t On, uint32_t Flags, uint32_t *Out, uint32_t Max);
uint32_t RkgDispCalcPowerOffAfter(uint32_t Failed, uint32_t VpOffDone);
uint32_t RkgDispCalcPowerFail(uint32_t Port, uint32_t Step);
const char *RkgDispCalcPowerStepName(uint32_t Step);
uint32_t RkgDispCalcPowerPort0Layer(uint64_t Win, const RKG_DISP_EDID_MODE *Applied, uint32_t AppliedPitch,
                                    uint32_t *Width, uint32_t *Height, uint32_t *Pitch);
uint32_t RkgDispCalcMixer(uint32_t PortSel, uint32_t LayerSel, uint32_t Vp, uint32_t LayerSelId, RKG_DISP_MIXER *Out);
const char *RkgDispCalcMixerName(uint32_t Reason);
uint32_t RkgDispCalcPowerPort0Gate(uint32_t Port0PowerOff, uint32_t FirstPortModeset);
const char *RkgDispCalcPowerGateName(uint32_t Port0PowerOff, uint32_t FirstPortModeset);
uint32_t RkgDispCalcPowerEvent(uint32_t Event, uint32_t Port, uint32_t Port0Off, uint32_t Port1Off);
uint32_t RkgDispCalcMpoRecordDirect(uint32_t Port, uint32_t Port0Off, uint32_t Port1Off, uint32_t Hidden);
const char *RkgDispCalcPowerEventName(uint32_t Event);
const char *RkgDispCalcPowerActionName(uint32_t Action);
uint32_t RkgDispCalcCommitRecordWhy(uint32_t ResumeRetry);
const char *RkgDispCalcCommitRecordWhyName(uint32_t Why);
uint32_t RkgDispCalcDpCommitRecordOnly(uint32_t TimingActive, uint32_t ChildPowerState);
uint32_t RkgDispCalcDpPowerRestoreAllowed(uint32_t Connected, uint32_t ClockKhz, uint32_t ChildPowerState,
                                          uint32_t TimingActive);
uint32_t RkgDispCalcHdrSwitchGate(uint32_t Lit, uint32_t PowerOff);
uint64_t RkgDispCalcOffTargetPa(uint64_t ScanPa, int32_t ScanSeq, int32_t CommitSeq);
uint32_t RkgDispCalcDisplaySwitch(uint32_t Default, uint32_t FromRegistry, uint32_t Value);
uint32_t RkgDispCalcRawSwitch(uint32_t Default, uint32_t FromRegistry, uint32_t Value);
uint32_t RkgDispCalcMaxPixelKhz(uint32_t Default, uint32_t FromRegistry, uint32_t Value);
uint32_t RkgDispCalcSwitchValue(uint32_t Kind, uint32_t Default, uint32_t FromRegistry, uint32_t Value);
uint32_t RkgDispCalcDeepColor(uint32_t DeepColor, uint32_t Port, const RKG_DISP_EDID_INFO *Info, uint32_t PixelKhz,
                              uint32_t *BitsPerColor, uint32_t *RateKhz);
uint32_t RkgDispCalcWireBits(uint32_t SetTimingValid, uint32_t SetTimingBits, uint32_t PolicyBits, uint32_t Pll10Ok);
const char *RkgDispCalcDeepColorWhyName(uint32_t Why);
uint32_t RkgDispCalcConnMask(uint32_t PortMask, uint32_t Port0Hpd, uint32_t Port1Connected, uint32_t DpConnected,
                             uint32_t ForceMask);
uint32_t RkgDispCalcConnStep(uint64_t Cur, uint32_t Mask, uint64_t *Next);
uint32_t RkgDispCalcConnSeqOf(uint64_t State);
uint32_t RkgDispCalcPBltRegCheck(const RKG_PRESENT_BLT_REG *Reg, uint32_t QueueCount);
const char *RkgDispCalcPBltRegField(uint32_t Reason);
uint32_t RkgDispCalcPBltSwap(uint32_t SrcFormat, uint32_t DstFormat);
uint64_t RkgDispCalcPBltConvVa(const RKG_PRESENT_BLT_REG *Reg);
uint32_t RkgDispCalcPBltConvReady(uint32_t SrcFormat, uint16_t RegVersion);
uint32_t RkgDispCalcPBltParams(const RKG_DISP_PBLT_FRAME *Frame, const RKG_DISP_BLT_RECT *Subs, uint32_t SubCount,
                               RKG_PRESENT_BLT_PARAMS *Out, uint32_t OutMax, uint32_t *Reason);
uint32_t RkgDispCalcPBltLayout(uint32_t Ops, uint32_t *StreamSize);
uint32_t RkgDispCalcPBltCall(uint64_t ParamsVa, uint64_t TemplateVa, uint32_t TemplateSize, uint32_t AddrReg,
                             uint32_t CallReg, uint32_t ValReg, uint64_t *Out, uint32_t OutMax, uint32_t *Reason);
uint32_t RkgDispCalcPBltStream(uint64_t DmaVa, uint64_t TemplateVa, uint32_t TemplateSize, uint32_t AddrReg,
                               uint32_t CallReg, uint32_t ValReg, const RKG_PRESENT_BLT_PARAMS *Params, uint32_t Ops,
                               uint64_t *Out, uint32_t OutSize, uint32_t *StreamSize, uint32_t *Reason);
const char *RkgDispCalcPBltReasonName(uint32_t Reason);
uint32_t RkgDispCalcSubmitClass(const RKG_DISP_SUB_PACKET *Pkt, uint32_t *Reason);
const char *RkgDispCalcSubmitClassName(uint32_t Class);
const char *RkgDispCalcSubmitReasonName(uint32_t Reason);
uint32_t RkgDispCalcAllocSegPlan(const RKG_DISP_SEG_IN *In, RKG_DISP_SEG_PLAN *Out);
uint32_t RkgDispCalcMpoAllocScannable(const RKG_DISP_FLIP_ALLOC *Alloc);
uint32_t RkgDispCalcDisplayableCaps(uint32_t GpuDisplay, uint32_t VopMmuReady, uint32_t Switch);
uint32_t RkgDispCalcDirectFlipCaps(uint32_t GpuDisplay, uint32_t VopMmuReady, RKG_DISP_DFLIP_CAPS *Out);
uint32_t RkgDispCalcApertureSeg(uint32_t VopMmuReady, uint64_t ApertureBase, uint32_t Preserve,
                                RKG_DISP_SEGDESC_PLAN *Out);
uint32_t RkgDispCalcDirectFlipSegOk(uint64_t SegBytes, uint32_t RequirementMB);
uint32_t RkgDispCalcFlipClass(uint32_t StdType, uint32_t PrivFlags, uint32_t Surf);
uint32_t RkgDispCalcWinHasAfbc(uint32_t Window);
uint32_t RkgDispCalcAfbcScanout(uint32_t DeskWin0, uint32_t DeskWin1, uint32_t *BadPort);
uint32_t RkgDispCalcAfbcOverlayScanout(uint32_t Pool0, uint32_t OverWin0, uint32_t Pool1, uint32_t OverWin1,
                                       uint32_t *BadPort, uint32_t *BadWin);
uint32_t RkgDispCalcFlipAllocPitch(uint32_t Layout, uint32_t ModePitch, uint32_t Width);
uint32_t RkgDispCalcDirectFlipAlloc(const RKG_DISP_DFLIP_MODE *Mode, const RKG_DISP_FLIP_ALLOC *Alloc, uint32_t Class,
                                    uint32_t Window);
const char *RkgDispCalcFlipClassName(uint32_t Class);
const char *RkgDispCalcFlipDownReasonName(uint32_t Reason);
const char *RkgDispCalcFlipDownKey(uint32_t Reason);
uint32_t RkgDispCalcDeskOpenPlan(uint32_t CurLayout, uint32_t WidthEqual, uint32_t HeightEqual, uint32_t Port);
const char *RkgDispCalcDeskOpenName(uint32_t How);
uint32_t RkgDispCalcDeskGeomPick(const RKG_DISP_WIN_GEOM *Rec, uint32_t WinW, uint32_t WinH, uint32_t Pitch,
                                 RKG_DISP_WIN_GEOM *Out);
uint32_t RkgDispCalcDeskGeomUse(uint32_t Got, uint32_t BusyAsNone);
uint32_t RkgDispCalcDeskAfbcGeom(const RKG_DISP_WIN_GEOM *Geom, uint32_t BufW, uint32_t BufH,
                                 RKG_DISP_MPO_CL_AFBC_IN *In);
uint32_t RkgDispCalcDeskLinearGeom(const RKG_DISP_WIN_GEOM *Geom, RKG_DISP_MPO_CL_IN *In);
void RkgDispCalcFlipTraceFill(RKG_DISP_FLIP_TRACE_ENTRY *Entry, uint32_t Seq, uint64_t Handle, uint64_t Pa,
                              uint32_t OwnerPid, uint32_t Source, uint32_t Layer, uint32_t Window, uint32_t Class,
                              const RKG_DISP_FLIP_ALLOC *Alloc, uint8_t Flags);
uint32_t RkgDispCalcFlipTransRecord(uint32_t Prev, uint32_t Cur);
uint32_t RkgDispCalcFlipOvLastPrev(uint32_t Stored);
uint32_t RkgDispCalcFlipOvLastStore(uint32_t Class);
const char *RkgDispCalcFlipTraceClassName(uint32_t Class);
const char *RkgDispCalcFlipTransPrevName(uint32_t Layer, uint32_t Prev);
uint32_t RkgDispCalcFlipCountsLine(uint32_t TraceOn, const uint32_t Layer0[RKG_DISP_FLIP_COUNT_CLASSES],
                                   const uint32_t Overlay[RKG_DISP_FLIP_TRACE_LAYERS - 1u][RKG_DISP_FLIP_COUNT_CLASSES],
                                   uint32_t Out[RKG_DISP_FLIP_COUNT_CELLS]);
const char *RkgDispCalcFlipCountKey(uint32_t Cell);
uint32_t RkgDispCalcGammaPack(uint32_t R, uint32_t G, uint32_t B);
uint32_t RkgDispCalcGammaPlan(uint32_t Port, uint32_t PortUsable, RKG_DISP_GAMMA_PLAN *Out);
uint32_t RkgDispCalcGammaSel(uint32_t Old, const RKG_DISP_GAMMA_PLAN *Plan);
const char *RkgDispCalcGammaResultName(uint32_t Result);
uint32_t RkgDispCalcGammaEvent(uint32_t Event, uint32_t Port, const RKG_DISP_GAMMA_STATE *State,
                               RKG_DISP_GAMMA_DECISION *Out);
const char *RkgDispCalcGammaEventName(uint32_t Event);
const char *RkgDispCalcGammaActionName(uint32_t Action);
const char *RkgDispCalcGammaWhyName(uint32_t Why);
uint32_t RkgDispCalcGammaRampCheck(uint32_t Type, uint64_t DataSize, const void *Data, uint32_t Matrix);
uint32_t RkgDispCalcGammaRampIdentity(uint32_t Index);
uint32_t RkgDispCalcGammaRampIsIdentity(const uint32_t *Entries, uint32_t Count);
uint32_t RkgDispCalcCtmPreset(uint32_t Preset, void *Data);
uint32_t RkgDispCalcGammaRampCompress10(uint32_t Value);
void RkgDispCalcGammaRampCompress(const uint32_t *In, uint32_t *Out, uint32_t Count);
uint32_t RkgDispCalcGammaRampToLut(uint32_t Type, uint64_t DataSize, const void *Data, uint32_t *Out);
const char *RkgDispCalcGammaRampReason(uint32_t Result);
uint32_t RkgDispCalcGammaWant(uint32_t User, uint32_t Compress);
const char *RkgDispCalcGammaWantName(uint32_t Want);
uint32_t RkgDispCalcTgtGammaPlan(uint32_t Target, uint32_t Connected, uint32_t Standby, uint32_t PortUsable,
                                 uint32_t Default, uint32_t Matrix, uint32_t CtmUsable, RKG_DISP_TGT_GAMMA_PLAN *Out);
const char *RkgDispCalcTgtGammaActionName(uint32_t Action);
const char *RkgDispCalcTgtGammaWhyName(uint32_t Why);
uint32_t RkgDispCalcAviRangePlan(uint32_t HasEdid, uint32_t Qs, uint32_t Vic, uint32_t RgbRange,
                                 RKG_DISP_AVI_RANGE_PLAN *Plan);
const char *RkgDispCalcAviRangeSourceName(uint32_t Source);
uint32_t RkgDispCalcAviQFromContents(const uint32_t *Contents, uint32_t *Vic, uint32_t *Q);
uint32_t RkgDispCalcDrmWriteTable(const uint8_t *Frame, RKG_DISP_BASE_WRITE *Out, uint32_t Max);
uint32_t RkgDispCalcDrmPktEn(uint32_t Cur, uint32_t On);
uint32_t RkgDispCalcTargetContent(uint32_t DdiContentType);
const char *RkgDispCalcDdiContentName(uint32_t DdiContentType);
const char *RkgDispCalcContentName(uint32_t ContentType);
uint32_t RkgDispCalcContentApplies(uint32_t Port, uint32_t FirstPortModeset);
uint32_t RkgDispCalcResumeAcquireUsable(uint32_t Status, uint32_t Width, uint32_t Height, uint32_t Pitch);
uint32_t RkgDispCalcResumeClass(uint32_t Port0Wanted, uint32_t Port0Standby, uint32_t TimingSame, uint64_t ScanPa,
                                uint64_t MainPa, uint64_t FwScanPa, uint32_t Port1Wanted, uint32_t Port1Enabled);
const char *RkgDispCalcResumeName(uint32_t Class);
uint32_t RkgDispCalcResumeHoldMs(void);
uint32_t RkgDispCalcResumeTestAccept(uint32_t PowerCycleTest);
uint32_t RkgDispCalcScdcErrReadGate(uint32_t Lit, uint32_t ScdcPresent, uint32_t HpdHigh);
uint32_t RkgDispCalcScdcErrCounts(uint32_t B0, uint32_t B1, uint32_t B2, uint32_t B3, uint32_t B4, uint32_t B5,
                                  uint32_t *Lane0, uint32_t *Lane1, uint32_t *Lane2);
uint32_t RkgDispCalcScdcErrSkip(uint32_t Lit, uint32_t ClocksOn);
const char *RkgDispCalcScdcErrSkipName(uint32_t Skip);
uint32_t RkgDispCalcPort1StartCleanup(uint32_t DspIfEn, uint32_t HpdHigh, uint32_t OtherMiss);
uint32_t RkgDispCalcPort1StartClearHdmi1(uint32_t DspIfEn);
uint32_t RkgDispCalcPostKeep(uint32_t Target, const RKG_DISP_POST_PORT *Port0, const RKG_DISP_POST_PORT *Port1,
                             uint32_t DpLit, uint32_t FwWidth, uint32_t FwHeight, RKG_DISP_POST_KEEP *Out);
uint32_t RkgDispCalcPostClean(uint32_t KeepPort, uint32_t DeskWin, uint32_t Width, uint32_t Height, uint32_t Pitch,
                              RKG_DISP_POST_CLEAN *Out);
uint32_t RkgDispCalcPort1HoldAction(uint32_t Held, uint32_t StandbyBefore, uint32_t RetryHeld);
uint32_t RkgDispCalcHdcpKsvOnes(const uint8_t *Ksv);
uint32_t RkgDispCalcHdcp14(uint32_t KsvOnes);
uint32_t RkgDispCalcHdcpRepeater(uint32_t Bcaps);
uint32_t RkgDispCalcHdcpKsvFifoReady(uint32_t Bcaps);
uint32_t RkgDispCalcHdcp22(uint32_t Hdcp2Version, uint32_t Read);
uint32_t RkgDispCalcHdcpResult(uint32_t ReadMask, uint32_t Why, uint32_t Nacks, uint32_t Timeouts);
const char *RkgDispCalcHdcpResultName(uint32_t Result);
uint32_t RkgDispCalcSetTimingPaths(const RKG_DISP_SET_TIMING_IN *In, uint32_t Count, RKG_DISP_SET_TIMING_OUT *Out,
                                   uint32_t Max, uint32_t Reported, const uint32_t *CurEncoding,
                                   const uint32_t *CurBits, RKG_DISP_SET_TIMING_REJECT *Reject);
const char *RkgDispCalcSetTimingName(uint32_t Result);
const char *RkgDispCalcSetTimingFieldName(uint32_t Field);
const char *RkgDispCalcSetTimingWireName(uint32_t Encoding);
uint32_t RkgDispCalcSetTimingLinkStatus(uint32_t Update, uint32_t Unsupported, uint32_t CommitOk);
uint32_t RkgDispCalcSetTimingPathOk(uint32_t CommitOk, uint32_t Update, uint32_t FailMask, uint32_t Target);
uint32_t RkgDispCalcSetTimingValid(uint32_t Update, uint32_t Unsupported);
uint32_t RkgDispCalcSetTimingHook(uint32_t Switch);
uint32_t RkgDispCalcFpOutClockKhz(uint32_t ClockKhz, uint32_t Stereo, uint32_t Fp3d, uint32_t Interlaced);
uint32_t RkgDispCalcWireCharKhz(uint32_t PixelKhz, uint32_t Bits, uint32_t Encoding);
uint32_t RkgDispCalcWireY420PhyRateKhz(uint32_t PixelKhz, uint32_t Bits);
uint32_t RkgDispCalcWirePhyRateKhz(uint32_t PixelKhz, uint32_t Bits, uint32_t Encoding);
uint32_t RkgDispCalcWirePhyBpc(uint32_t Encoding, uint32_t Bits);
uint32_t RkgDispCalcWireFormat(uint32_t DeepColor, uint32_t WireFormat, uint32_t Port, const RKG_DISP_EDID_INFO *Info,
                               uint32_t PixelKhz, uint32_t Vic, uint32_t SetTimings);
uint32_t RkgDispCalcWireDeepColorCap(uint32_t DeepColor, uint32_t Wire);
uint32_t RkgDispCalcYuvEncoding(uint32_t Port, uint32_t FirstPortModeset, uint32_t SetTimingValid, uint32_t Encoding);
uint32_t RkgDispCalcYuvCsc(uint32_t ColorSpace);
uint32_t RkgDispCalcVpDither(uint32_t Encoding, uint32_t Bits);
uint32_t RkgDispCalcVpDspCtrl(uint32_t Encoding, uint32_t Bits, uint32_t Standby, uint32_t Keep, uint32_t Interlaced);
uint32_t RkgDispCalcDpVpDspCtrl(uint32_t Encoding, uint32_t Bits, uint32_t Standby, uint32_t Keep);
uint32_t RkgDispCalcDpVpWrites(uint32_t Vp, uint32_t Encoding, uint32_t CoreLog, uint32_t OutLog,
                               RKG_DISP_WIN_WRITE *Out, uint32_t Max);
void RkgDispCalcDpWireWant(uint32_t SetTimingValid, uint32_t Encoding, uint32_t Bits, uint32_t *Enc,
                           uint32_t *BitDepth);
uint32_t RkgDispCalcDpWireSame(uint32_t WantEnc, uint32_t WantBits, uint32_t NowEnc, uint32_t NowBits);
uint32_t RkgDispCalcYuvVpWrites(uint32_t Vp, uint32_t Encoding, RKG_DISP_WIN_WRITE *Out, uint32_t Max);
uint32_t RkgDispCalcYuvWinWrite(uint32_t IsCluster, uint32_t Encoding, uint32_t Csc, RKG_DISP_WIN_WRITE *Out);
uint32_t RkgDispCalcWinTableYuv(RKG_DISP_WIN_WRITE *W, uint32_t N, uint32_t Window, uint32_t Encoding, uint32_t Csc);
uint32_t RkgDispCalcWinTableIds(RKG_DISP_WIN_WRITE *W, uint32_t N, uint32_t Window, uint32_t Ctrl1);
const char *RkgDispCalcYuvName(uint32_t Encoding);
uint32_t RkgDispCalcSetTimingRecord(const RKG_DISP_SET_TIMING_REC_IN *In, uint32_t Count, RKG_DISP_SET_TIMING_REC *Rec,
                                    uint32_t Max);
uint32_t RkgDispCalcHdrCaps(uint32_t DdiLevel, uint32_t HdrCaps);
uint32_t RkgDispCalcHdrCapsEffective(uint32_t HdrCaps, uint32_t GpuDisplay, uint32_t SetTimingsHooked, uint32_t *Why);
uint32_t RkgDispCalcMonitorLinkCaps(const RKG_DISP_EDID_INFO *Info, uint32_t VariableRefresh);
uint32_t RkgDispCalcS3dPair(uint32_t SrcType, uint32_t SrcW, uint32_t SrcH, uint32_t TgtW, uint32_t TgtH,
                            uint32_t TgtFp3d, uint32_t TgtInterlaced);
uint32_t RkgDispCalcS3dPairPath(uint32_t TgtIsHdmi, uint32_t SrcPinned, uint32_t SrcType, uint32_t TgtPinned,
                                uint32_t SrcW, uint32_t SrcH, uint32_t TgtW, uint32_t TgtH, uint32_t TgtFp3d,
                                uint32_t TgtInterlaced);
uint32_t RkgDispCalcTargetModeSetCreate(uint32_t ModeCount);
const char *RkgDispCalcS3dPairName(uint32_t Result);
const char *RkgDispCalcS3dSourceTypeName(uint32_t SrcType);
uint32_t RkgDispCalcCommitSourceTypeOk(uint32_t SrcType);
uint32_t RkgDispCalcHdrSourceFormat(uint32_t HdrCaps, uint32_t SetTimings, uint32_t LinkCaps);
uint32_t RkgDispCalcHdrSourceModeFormat(uint32_t HdrCaps, uint32_t SetTimings, uint32_t LinkCaps, uint32_t DeskWindow,
                                        uint32_t Width, uint32_t Height, uint32_t *Why);
const char *RkgDispCalcHdrSourceWhyName(uint32_t Why);
uint32_t RkgDispCalcCommitSourceFormatOk(uint32_t PixelFormat, uint32_t HdrCaps, uint32_t SetTimings);
uint32_t RkgDispCalcCommitScanFormat(uint32_t PixelFormat);
void RkgDispCalcModeBehaviorAnswer(uint32_t Request, uint32_t GpuDisplay, uint32_t HdrCaps, uint32_t *Satisfied,
                                   uint32_t *NotSatisfied, uint32_t *WhyHdr, uint32_t *WhyColor);
const char *RkgDispCalcModeBehaviorWhyName(uint32_t Why);
uint32_t RkgDispCalcResumeScanState(uint64_t ScanPa, uint64_t TargetPa, uint64_t FwScanPa);
const char *RkgDispCalcResumeScanName(uint32_t State);
uint32_t RkgDispCalcChildPowerAction(uint32_t On, uint32_t Gate, uint32_t ResumeRetry);
uint32_t RkgDispCalcPort0RetryFirst(uint64_t VsyncDelta, uint32_t IrqEnable);
uint32_t RkgDispCalcPort0RetryProbe(uint64_t VsyncDelta, uint32_t IntRaw);
uint32_t RkgDispCalcColorPortState(uint32_t Standby, uint32_t PowerOff);
uint32_t RkgDispCalcPowerOnColor(uint32_t GammaBefore, uint32_t GammaAfter, uint32_t CtmBefore, uint32_t CtmAfter);
uint32_t RkgDispCalcSetTimingPower(const RKG_DISP_STPWR_IN *In, RKG_DISP_STPWR_OUT *Out);
const char *RkgDispCalcSetTimingPowerWhyName(uint32_t Why);
const char *RkgDispCalcPowerPort0GeomSourceName(uint32_t Source);
uint32_t RkgDispCalcPowerPort0Record(const RKG_DISP_WIN_GEOM *Geom, const RKG_DISP_EDID_MODE *Desired,
                                     RKG_DISP_WIN_GEOM *OutGeom);
uint32_t RkgDispCalcPowerPort0Geom(uint32_t WinClass, const RKG_DISP_EDID_MODE *Applied, uint32_t RecordedValid,
                                   const RKG_DISP_WIN_GEOM *Recorded, uint32_t SrcW, uint32_t SrcH, uint32_t SrcPitch,
                                   uint32_t Scaling, uint64_t Win, uint32_t AppliedPitch, RKG_DISP_WIN_GEOM *OutGeom,
                                   uint32_t *OutSource);
uint32_t RkgDispCalcSetTimingPathStatus(uint32_t Update, uint32_t Unsupported, uint32_t CommitOk,
                                        uint32_t Port0WakeFailed);
uint32_t RkgDispCalcPort0DiscDispatch(uint32_t Pending, uint32_t DdiInFlight, uint32_t Stopping,
                                      uint32_t HpdThreadRunning);
const char *RkgDispCalcPort0DiscSourceName(uint32_t Source);
const char *RkgDispCalcPort0DiscContextName(uint32_t Context);
uint32_t RkgDispCalcResumePort0FailAction(uint32_t RetryStopped, uint32_t PowerFailDisc, uint32_t LeftOff,
                                          uint32_t Connected);
uint32_t RkgDispCalcPort0TakeoverProbe(uint32_t DspCtrl, uint32_t SnapPhyVerdict);
uint32_t RkgDispCalcPort0TakeoverStandby(uint32_t DspCtrl, uint32_t SnapPhyVerdict, uint32_t Probe);
const char *RkgDispCalcPort0TakeoverWhy(uint32_t DspCtrl, uint32_t SnapPhyVerdict, uint32_t Probe);
uint32_t RkgDispCalcOvlWaitVps(uint32_t CfgDone, uint32_t SelfVp, uint32_t IdleVps);
uint32_t RkgDispCalcReadyMask(uint32_t FwScanUsable, uint32_t Port0LeftOff, uint32_t Port0VpStandby, uint32_t Port1Lit,
                              uint32_t DpLit);
uint32_t RkgDispCalcOffTargetReportable(uint32_t Kind, uint64_t ScanPa, uint32_t ScanRefused, int32_t ScanSeq,
                                        int32_t CommitSeq, uint64_t *OutPa);
uint32_t RkgDispCalcSetTimingPort0Unlit(uint32_t Update, uint32_t Active, uint32_t FirstPortModeset, uint32_t PortOff,
                                        uint32_t Connected, uint32_t Port0VpStandby, uint32_t Port0LeftOff);
uint32_t RkgDispCalcRestoreStopReadEdid(uint32_t FirstPortModeset, uint32_t SnapValid, uint32_t EdidValid);
uint32_t RkgDispCalcPort0NotScanning(uint32_t PortPowerOff, uint32_t Port0LeftOff, uint32_t Port0VpStandby);
uint32_t RkgDispCalcVp2Scanning(uint32_t FwScanUsable, uint32_t PortPowerOff, uint32_t Port0LeftOff,
                                uint32_t Port0VpStandby, uint32_t DspCtrl);
uint32_t RkgDispCalcPort0CursorLateBind(uint32_t HwCursor, uint64_t CursorPa, uint32_t Bound, uint32_t Failed,
                                        uint32_t Port0NotScanning);
uint32_t RkgDispCalcPort0DeskBackMst(uint32_t NoScan, uint32_t ClusterMst, uint64_t FwScanPa);
uint32_t RkgDispCalcRestoreMst(uint32_t DeskOnly, uint32_t DeskWin, uint64_t OldPa, uint64_t FwScanPa);
uint32_t RkgDispCalcStopHandoverNoScanWrite(uint64_t CurPa, uint64_t CachedPa, uint64_t FwScanPa);
uint32_t RkgDispCalcHandbackFailPoint(uint32_t Value);
uint32_t RkgDispCalcHandbackFailStale(uint32_t Boot, uint32_t Mark, uint32_t MarkOk, uint32_t CacheDone,
                                      uint32_t CacheBoot);
uint32_t RkgDispCalcHandbackFailWriteback(uint32_t Armed);
uint32_t RkgDispCalcHandbackFailRollback(uint32_t Armed);
uint32_t RkgDispCalcWbKeptCursorLateBind(uint32_t Kind);
uint32_t RkgDispCalcResumePort0Standby(uint32_t DspCtrl, uint32_t PhyLive);
uint32_t RkgDispCalcVisCloseAction(uint32_t PortReady, uint32_t VpStandby, uint32_t WinEnabled, uint32_t CfgPending);
uint32_t RkgDispCalcDpDeskCloseAction(uint32_t WinEnabled, uint32_t MstNonzero, uint32_t CfgPending,
                                      uint32_t VpStandby);
const char *RkgDispCalcDpCloseActionName(uint32_t Action);
uint32_t RkgDispCalcDpDeskCloseWrites(RKG_DISP_WIN_WRITE *Out, uint32_t Max);
uint32_t RkgDispCalcDpLitCloseNeed(uint64_t ScanPa, uint32_t WinEnabled);
uint32_t RkgDispCalcMpoAllOffDesk(uint32_t DeskWinOn, uint32_t PortReady, uint32_t MmuReady, uint64_t DeskScanAddr,
                                  uint64_t ApertureBase, uint64_t ApertureSize);
const char *RkgDispCalcMpoAllOffDeskName(uint32_t Desk);
uint32_t RkgDispCalcMpoAllOffClass(uint32_t CloseMask, uint32_t KeepMask, uint32_t IdleMask);
uint32_t RkgDispCalcMpoAllOffVpStandby(uint32_t Port, uint32_t Scanning, uint32_t DspCtrl);
uint32_t RkgDispCalcMpoAllOffPlan(const RKG_DISP_MPO_ALLOFF_IN *In, RKG_DISP_MPO_ALLOFF_PLAN *Out);
uint32_t RkgDispCalcTdrScanClose(const RKG_DISP_TDR_CLOSE_IN *In, RKG_DISP_TDR_CLOSE_PLAN *Out);
uint32_t RkgDispCalcVopMmuFaultTestWin(uint32_t SwitchVal, uint32_t Port, uint32_t DeskWin);
uint32_t RkgDispCalcVopMmuFaultTestPlan(uint32_t SwitchVal, uint32_t MmuReady, uint32_t AlreadyDone, uint32_t Port,
                                        uint32_t PortScanning, uint32_t DeskWin, uint32_t CandidateWinEn,
                                        RKG_DISP_FAULTTEST_PLAN *Out);
void RkgDispCalcCchgInit(RKG_DISP_CCHG_QUEUE *Q);
uint32_t RkgDispCalcCchgPush(RKG_DISP_CCHG_QUEUE *Q, uint32_t Target, uint32_t Status, uint32_t LinkTargetType,
                             uint64_t *OutId);
uint32_t RkgDispCalcCchgPop(RKG_DISP_CCHG_QUEUE *Q, RKG_DISP_CCHG_ENTRY *Out);
uint32_t RkgDispCalcCchgLast(const RKG_DISP_CCHG_QUEUE *Q, uint32_t Target, uint32_t Class, uint32_t *OutStatus,
                             uint64_t *OutId);
uint64_t RkgDispCalcCchgLinkId(RKG_DISP_CCHG_QUEUE *Q, uint32_t Target, uint32_t Status);
void RkgDispCalcCchgLinkSet(RKG_DISP_CCHG_QUEUE *Q, uint32_t Target, uint32_t Status, uint64_t Id);
uint32_t RkgDispCalcCchgNeedsQueue(uint32_t HaveLast, uint32_t LastStatus, uint32_t Status);
uint32_t RkgDispCalcCchgMonStatus(uint32_t Reported);
uint32_t RkgDispCalcCchgLinkType(uint32_t Uid);
const char *RkgDispCalcCchgStatusName(uint32_t Status);
const char *RkgDispCalcCchgDetectTypeName(uint32_t Type);
const char *RkgDispCalcCchgDetectWhyName(uint32_t Why);
uint32_t RkgDispCalcCchgDetect(uint32_t Type, uint32_t Target, uint32_t HpdOn, uint32_t ReportedMask,
                               uint32_t *OutAction, uint32_t *OutWalk, uint32_t *OutWhy);
uint32_t RkgDispCalcCchgIndicate(uint32_t Hooked, uint32_t HpdOn, uint32_t HaveLast, uint32_t LastStatus,
                                 uint32_t Status);
uint32_t RkgDispCalcCchgEnablePick(uint32_t PendingSet, uint32_t PendingStatus, uint32_t Sampled);
uint32_t RkgDispCalcCchgPollDiff(const RKG_DISP_CCHG_QUEUE *Q, uint32_t ReportedMask, uint32_t ConnectedMask,
                                 uint32_t *OutGivenOn);
uint32_t RkgDispCalcConnChangeHook(uint32_t Switch, uint32_t SetTimingsHooked);
uint32_t RkgDispCalcEngineResetPlan(const RKG_DISP_RST_IN *In, RKG_DISP_RST_PLAN *Out);
const char *RkgDispCalcEngineResetName(uint32_t Code);
const char *RkgDispCalcEngineResetStepName(uint32_t Step);
uint32_t RkgDispCalcEngineResetKept(const uint32_t Before[RKG_DISP_RST_RB_COUNT],
                                    const uint32_t After[RKG_DISP_RST_RB_COUNT], uint32_t *ChangedMask);
uint32_t RkgDispCalcEngineResetSaveOff(uint32_t Index);
uint32_t RkgDispCalcEngineResetRestore(const uint32_t Before[RKG_DISP_RST_RB_COUNT],
                                       const uint32_t After[RKG_DISP_RST_RB_COUNT], uint32_t LitMask,
                                       RKG_DISP_RST_RESTORE *Out);
uint32_t RkgDispCalcEngineResetRestoreWrites(const uint32_t Saved[RKG_DISP_RST_SAVE_COUNT], RKG_DISP_BASE_WRITE *W,
                                             uint32_t Cap);
const char *RkgDispCalcEngineResetActName(uint32_t Act);
uint32_t RkgDispCalcPwrEnsureDecide(uint32_t Reported, uint32_t Started, uint32_t Stopped, uint32_t Held, uint32_t Ctx,
                                    uint32_t AdapterDown);
uint32_t RkgDispPwrAllOff(const RKG_DISP_PD_OFF_IN *In);
uint32_t RkgDispCalcPwrPdOffPlan(const RKG_DISP_PD_OFF_STATE *In, RKG_DISP_PD_OFF_PLAN *Out);
const char *RkgDispCalcPwrPdOffName(uint32_t Action);
uint32_t RkgDispCalcPwrPdOnWrites(uint32_t Cur, RKG_DISP_PD_WRITE *Out);
uint32_t RkgDispCalcPwrF1Verdict(uint32_t Status);
const char *RkgDispCalcPwrF1VerdictName(uint32_t Verdict);
const char *RkgDispCalcReadyStepName(uint32_t Step);
uint32_t RkgDispCalcReadyLine(const RKG_DISP_READY_IN *In, char *Out, uint32_t OutChars);
uint32_t RkgDispCalcSnapGroup(const RKG_DISP_SNAP_ITEM *Item);
const char *RkgDispCalcSnapGroupName(uint32_t Group);
void RkgDispCalcSnapDiffInit(RKG_DISP_SNAP_DIFF *Diff);
void RkgDispCalcSnapDiffAdd(RKG_DISP_SNAP_DIFF *Diff, const RKG_DISP_SNAP_ITEM *Item, uint32_t Bits);
uint32_t RkgDispCalcSnapDiffText(const RKG_DISP_SNAP_DIFF *Diff, uint32_t Written, char *Buf, uint32_t Cap);
uint32_t RkgDispCalcFwScanPack(const RKG_DISP_FWSCAN_REC *In, void *Buf, uint32_t Size);
uint32_t RkgDispCalcFwScanWhy(const void *Buf, uint32_t Size);
const char *RkgDispCalcFwScanWhyName(uint32_t Why);
uint32_t RkgDispCalcFwScanUnpack(const void *Buf, uint32_t Size, RKG_DISP_FWSCAN_REC *Out);
uint32_t RkgDispCalcFwScanCompatible(const RKG_DISP_FWSCAN_REC *Rec, uint32_t CurWidth, uint32_t CurHeight,
                                     uint32_t CurPitch, uint32_t CurFormat);
const char *RkgDispCalcScanSrcName(uint32_t Src);

#endif  // DISPOUT_CALC_DECLS_H
