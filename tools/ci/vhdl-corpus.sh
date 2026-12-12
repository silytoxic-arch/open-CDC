#!/usr/bin/env bash
# VHDL regression on real open-source code, pinned to fixed commits.
#
#   tools/ci/vhdl-corpus.sh <bin-dir> [work-dir]
#
# 1. Parses every .vhd/.vhdl file of seven projects (~2300 files); only the
#    files listed in REJECT (documentation snippets, templates, VHDL-2019)
#    may fail, and they must fail.
# 2. Elaborates and analyzes the open-logic clock-crossing components, a
#    fully featured neorv32 SoC and surf's Xilinx clock manager (MMCM/PLL
#    primitive models) and async FIFO, and the microwatt POWER SoC (VHDL-2008,
#    Verilog UART, Lattice ECP5 PLL declared as a local component; and the Arty
#    A7 configuration with LiteDRAM, LiteEth and LiteSDCard, five clock
#    domains), and two Digilent IP cores that use Vivado IP from their .xci
#    configuration (ZmodScopeController: FIFO Generator, MMCM, OSERDES;
#    MIPI CSI-2 receiver: AXI-Stream FIFOs and ILA debug cores), plus each
#    FIFO .xci of the Digilent library on its own, and two Digilent board
#    demos with their Vivado IP (Cmod A7 GPIO: Clocking Wizard; Nexys A7 out-of-
#    box demo: Clocking Wizard, block ROM, CORDIC, XADC, the DDR2 memory
#    interface), and five Pmod IP cores (Vivado block design netlists: AXI
#    GPIO, IIC, UART 16550, Quad SPI, Timer, Slice, Concat, Constant; ports from
#    the component files; Digilent's pmod_bridge and PWM from the library as IP
#    repository); the CDC summaries must match.
set -euo pipefail

BIN=$(cd "$1" && pwd)
WORK=${2:-$(mktemp -d)}
mkdir -p "$WORK"
WORK=$(cd "$WORK" && pwd)
cd "$WORK"

fetch() { # name url commit
    if [ ! -d "$1/.git" ]; then
        git init -q "$1"
        git -C "$1" remote add origin "$2"
    fi
    # a global Git LFS filter (git lfs install) without git-lfs on PATH must not
    # break the checkout: the analyzed sources are no LFS objects
    git -C "$1" config filter.lfs.required false
    git -C "$1" config filter.lfs.process ""
    git -C "$1" config filter.lfs.smudge cat
    git -C "$1" config filter.lfs.clean cat
    # already at the pinned commit with a clean tree: no network needed
    if [ "$(git -C "$1" rev-parse -q --verify HEAD 2>/dev/null)" = "$3" ] &&
       [ -z "$(git -C "$1" status --porcelain --untracked-files=no 2>/dev/null)" ]; then
        return 0
    fi
    # a network hiccup (TLS or connection timeout) must not fail the run: retry
    local n
    for n in 1 2 3 4; do
        git -C "$1" fetch -q --depth 1 origin "$3" && break
        [ "$n" = 4 ] && { echo "::error::cannot fetch $2 ($3)"; return 1; }
        echo "fetch $1 failed (attempt $n), retrying in $((n * 10)) s"
        sleep $((n * 10))
    done
    git -C "$1" checkout -q -f FETCH_HEAD # -f: files of an interrupted earlier checkout
}
fetch open-logic https://github.com/open-logic/open-logic d9f123aae1c6022288782668067311f9794da0a2
fetch neorv32    https://github.com/stnolting/neorv32    6536b6f43b8372654fff56bc448852bb8f128094
fetch PoC        https://github.com/VLSI-EDA/PoC         8c39b2407a97ec81b8601c4b64e4d2e2141ab9cf
fetch osvvm      https://github.com/OSVVM/OSVVM          716d751566b4fb6479f69c38cc01790744c911b7
fetch surf       https://github.com/slaclab/surf         f0b5e3a7b5ab191be1cb5f4453e418299181c9d8
fetch microwatt  https://github.com/antonblanchard/microwatt f341bed306a9a7281bf65200df8cc1f0a002617d
fetch vivado-library https://github.com/Digilent/vivado-library 0362ce72d39eebc400fdabacff706ee7fa8ad564
fetch cmod-a7-gpio https://github.com/Digilent/Cmod-A7-35T-GPIO 793bb5f4fbf4218389922627eda009fcea75440c
fetch nexys-a7-oob https://github.com/Digilent/Nexys-A7-100T-OOB ad719f27d37dea4a7af3224657f41f7c909b66d2
# daveshah1/CSI2Rx (MIT): a MIPI CSI-2 camera receiver; its Genesys2 demo (OV13850 camera to DDR3 frame buffer
# and DVI output) as a Vivado project
fetch CSI2Rx https://github.com/daveshah1/CSI2Rx 582f870d31404f58fffa557459b4c0dbd9b85937

# ---- 1. parser -------------------------------------------------------------
REJECT=(
    open-logic/doc/axi/slave/RbExample.vhd        # documentation snippet, not a design file
    osvvm/OsvvmSettingsPkg_template.vhd           # template with placeholders
    osvvm/DynamicVectorGenericPkg.vhd             # VHDL-2019 syntax
    microwatt/litedram/gen-src/no-init-mem.vhdl   # architecture without 'begin' (not legal VHDL)
)
fail=0
for repo in open-logic neorv32 PoC osvvm surf microwatt vivado-library cmod-a7-gpio nexys-a7-oob; do
    # (no mapfile: macOS ships bash 3.2)
    files=()
    while IFS= read -r -d '' f; do files+=("$f"); done < <(find "$repo" \( -name '*.vhd' -o -name '*.vhdl' \) -print0 | LC_ALL=C sort -z)
    ok=()
    for f in "${files[@]}"; do
        skip=0
        for r in "${REJECT[@]}"; do [ "$f" = "$r" ] && skip=1; done
        [ $skip = 0 ] && ok+=("$f")
    done
    if ! "$BIN/opencdc-vhdl-parse" "${ok[@]}" > "parse-$repo.log"; then
        echo "::error::VHDL parse errors in $repo"; grep -E "error" "parse-$repo.log" | head -20; fail=1
    fi
    tail -1 "parse-$repo.log"
done
for r in "${REJECT[@]}"; do
    if "$BIN/opencdc-vhdl-parse" "$r" > /dev/null; then
        echo "::error::$r was expected to be rejected"; fail=1
    fi
done

# ---- 2. elaboration and CDC analysis ---------------------------------------
python3 - "$WORK" <<'EOF'
import glob, json, os, re, sys
work = sys.argv[1]
olo = os.path.join(work, "open-logic/src/base/vhdl")
files = sorted(glob.glob(olo + "/olo_base_pkg_*.vhd")) + sorted(f for f in glob.glob(olo + "/*.vhd") if "pkg" not in f)
open(os.path.join(work, "olo.sdc"), "w").write(
    "create_clock -name in_clk -period 10 [get_ports In_Clk]\n"
    "create_clock -name out_clk -period 7 [get_ports Out_Clk]\n"
    "set_clock_groups -asynchronous -group [get_clocks in_clk] -group [get_clocks out_clk]\n")
for top, gen in [("olo_base_cc_bits", {"Width_g": 4}), ("olo_base_cc_pulse", {"NumPulses_g": 2}),
                 ("olo_base_cc_simple", {"Width_g": 8}), ("olo_base_cc_status", {"Width_g": 8}),
                 ("olo_base_cc_handshake", {"Width_g": 8}), ("olo_base_fifo_async", {"Width_g": 8, "Depth_g": 16})]:
    json.dump({"format": "opencdc-project", "version": 1, "name": top, "top": top,
               "sources": [{"file": f, "library": "olo"} for f in files],
               "parameters": gen,
               # open-logic's own scoped constraints (read_xdc -ref, as olo_base_constraints_amd.tcl does)
               "constraints": ["olo.sdc"] + [{"file": os.path.join(work, "open-logic/src/base/tcl", m + ".tcl"),
                                              "ref": m}
                                             for m in ("olo_base_cc_reset", "olo_base_cc_bits", "olo_base_cc_simple",
                                                       "olo_base_reset_gen", "olo_base_ram_sdp")]},
              open(os.path.join(work, top + ".ocdc.json"), "w"), indent=1)
neo = os.path.join(work, "neorv32/rtl/core")
nfiles = [neo + "/neorv32_package.vhd"] + sorted(f for f in glob.glob(neo + "/*.vhd") if "package" not in f)
params = {"CLOCK_FREQUENCY": 100000000, "IO_GPIO_NUM": 8, "IO_PWM_NUM": 4}
for g in ("OCD_EN RISCV_ISA_C RISCV_ISA_M RISCV_ISA_U RISCV_ISA_Zaamo RISCV_ISA_Zalrsc RISCV_ISA_Zba RISCV_ISA_Zbb "
          "RISCV_ISA_Zbc RISCV_ISA_Zbkb RISCV_ISA_Zbkc RISCV_ISA_Zbkx RISCV_ISA_Zbs RISCV_ISA_Zcb RISCV_ISA_Zfinx "
          "RISCV_ISA_Zicntr RISCV_ISA_Zicond RISCV_ISA_Zihpm RISCV_ISA_Zknd RISCV_ISA_Zkne RISCV_ISA_Zknh "
          "RISCV_ISA_Zksed RISCV_ISA_Zksh RISCV_ISA_Xcfu ICACHE_EN DCACHE_EN XBUS_EN IO_CLINT_EN IO_UART0_EN "
          "IO_UART1_EN IO_SPI_EN IO_SDI_EN IO_TWI_EN IO_TWD_EN IO_WDT_EN IO_TRNG_EN IO_CFS_EN IO_NEOLED_EN "
          "IO_ONEWIRE_EN IO_DMA_EN IO_SLINK_EN IO_TRACEBUF_EN IMEM_EN DMEM_EN").split():
    params[g] = "true"
open(os.path.join(work, "neo.sdc"), "w").write("create_clock -name clk -period 10 [get_ports clk_i]\n")
json.dump({"format": "opencdc-project", "version": 1, "name": "neorv32", "top": "neorv32_top",
           "sources": [{"file": f, "library": "neorv32"} for f in nfiles],
           "parameters": params, "constraints": ["neo.sdc"]},
          open(os.path.join(work, "neorv32.ocdc.json"), "w"), indent=1)
# surf: Xilinx clock manager (MMCM/PLL primitives through unisim) and the inferred async FIFO
surf = ["base/general/rtl/StdRtlPkg.vhd", "base/general/rtl/TextUtilPkg.vhd", "axi/axi-lite/rtl/AxiLitePkg.vhd",
        "xilinx/7Series/general/rtl/ClockManager7Pkg.vhd", "base/general/rtl/RstPipeline.vhd",
        "base/general/rtl/RegisterVector.vhd", "base/sync/rtl/Synchronizer.vhd", "base/sync/rtl/SynchronizerVector.vhd",
        "base/sync/rtl/SynchronizerEdge.vhd", "base/sync/rtl/SynchronizerOneShot.vhd", "base/sync/rtl/RstSync.vhd",
        "base/ram/inferred/DualPortRam.vhd", "base/ram/inferred/LutRam.vhd",
        "base/ram/inferred/SimpleDualPortRamInferred.vhd", "base/ram/inferred/TrueDualPortRamInferred.vhd",
        "base/ram/xilinx/SimpleDualPortRamXpm.vhd", "base/ram/xilinx/TrueDualPortRamXpm.vhd",
        "base/ram/dummy/SimpleDualPortRamAlteraMfDummy.vhd", "base/ram/dummy/TrueDualPortRamXpmAlteraMfDummy.vhd",
        "base/ram/rtl/SimpleDualPortRam.vhd", "base/ram/rtl/TrueDualPortRam.vhd", "base/fifo/rtl/inferred/FifoWrFsm.vhd",
        "base/fifo/rtl/inferred/FifoRdFsm.vhd", "base/fifo/rtl/inferred/FifoAsync.vhd",
        "base/fifo/rtl/inferred/FifoSync.vhd", "base/fifo/rtl/FifoOutputPipeline.vhd", "base/fifo/rtl/xilinx/FifoXpm.vhd",
        "base/fifo/rtl/dummy/FifoAlteraMfDummy.vhd", "base/fifo/rtl/Fifo.vhd", "axi/axi-lite/rtl/AxiLiteAsync.vhd",
        "axi/bridge/rtl/AxiLiteToDrp.vhd", "xilinx/general/tb/MmcmEmulation.vhd",
        "xilinx/7Series/general/rtl/ClockManager7.vhd"]
open(os.path.join(work, "cm7.sdc"), "w").write(
    "create_clock -name clkIn -period 8 [get_ports clkIn]\n"
    "create_clock -name axilClk -period 6.4 [get_ports axilClk]\n"
    "set_clock_groups -asynchronous -group [get_clocks -include_generated_clocks clkIn] -group [get_clocks axilClk]\n")
open(os.path.join(work, "gty.sdc"), "w").write(
    "create_clock -name ref -period 6.4 [get_ports {qPllRefClk[0]}]\n"
    "create_clock -name axil -period 6.4 [get_ports axilClk]\n"
    "set_clock_groups -asynchronous -group ref -group axil\n")
surf.append("xilinx/UltraScale+/gtyUs+/rtl/GtyUltraScaleQuadPll.vhd")
open(os.path.join(work, "fifo.sdc"), "w").write(
    "create_clock -name wr -period 8 [get_ports wr_clk]\n"
    "create_clock -name rd -period 6 [get_ports rd_clk]\n"
    "set_clock_groups -asynchronous -group [get_clocks wr] -group [get_clocks rd]\n")
for name, top, gen, sdc in [
        ("surf_cm7_mmcm", "ClockManager7", {"TYPE_G": '"MMCM"', "NUM_CLOCKS_G": 3, "CLKIN_PERIOD_G": "8.0",
                                            "CLKFBOUT_MULT_F_G": "8.0", "CLKOUT0_DIVIDE_F_G": "4.0",
                                            "CLKOUT1_DIVIDE_G": 8, "CLKOUT2_DIVIDE_G": 16}, "cm7.sdc"),
        ("surf_cm7_pll", "ClockManager7", {"TYPE_G": '"PLL"', "NUM_CLOCKS_G": 3, "CLKFBOUT_MULT_G": 8,
                                           "CLKOUT0_DIVIDE_G": 4, "CLKOUT1_DIVIDE_G": 8, "CLKOUT2_DIVIDE_G": 16},
         "cm7.sdc"),
        ("surf_fifo_async", "FifoAsync", {"DATA_WIDTH_G": 8, "ADDR_WIDTH_G": 4}, "fifo.sdc"),
        ("surf_gty_qpll", "GtyUltraScaleQuadPll", {}, "gty.sdc")]:
    json.dump({"format": "opencdc-project", "version": 1, "name": name, "top": top,
               "sources": [{"file": os.path.join(work, "surf", f), "library": "surf"} for f in surf],
               "parameters": gen, "constraints": [sdc]},
              open(os.path.join(work, name + ".ocdc.json"), "w"), indent=1)
# surf transceivers: Transceivers Wizard (gtwizard_ultrascale) .xci models in their SURF wrappers
sw = os.path.join(work, "surf")
def surf_project(name, top, files, sdc, gen=None):
    json.dump({"format": "opencdc-project", "version": 1, "name": name, "top": top,
               "sources": [{"file": os.path.join(sw, f), "library": "surf"} if f.endswith(".vhd") else os.path.join(sw, f)
                           for f in files],
               "parameters": gen or {}, "constraints": [sdc]},
              open(os.path.join(work, name + ".ocdc.json"), "w"), indent=1)
pgp3_xci = ["protocols/pgp/pgp3/gthUs+/ip/Pgp3GthUsIp%s/Pgp3GthUsIp%s.xci" % (r, r) for r in ["10G", "12G", "15G", "3G", "6G"]]
open(os.path.join(work, "pgp3_wrapper.sdc"), "w").write(
    "create_clock -name stable -period 6.4 [get_ports stableClk]\n"
    "create_clock -name axil -period 8 [get_ports axilClk]\n"
    "set_clock_groups -asynchronous -group stable -group axil\n")
surf_project("surf_pgp3_gth_wrapper", "Pgp3GthUsIpWrapper",
             surf[:-1] + ["protocols/pgp/pgp3/gthUs+/rtl/Pgp3GthUsIpWrapper.vhd"] + pgp3_xci, "pgp3_wrapper.sdc")
# the whole PGPv3 core on the GTH (Pgp3GthUs), DRP and monitoring enabled
open(os.path.join(work, "pgp3_core.sdc"), "w").write(
    "create_clock -name stable -period 6.4 [get_ports stableClk]\n"
    "create_clock -name axil -period 8 [get_ports axilClk]\n"
    "# the transceiver's user clocks (TX and RX) and the fabric clocks are unrelated\n"
    "set_clock_groups -asynchronous -group [get_clocks stable] -group [get_clocks axil] \\\n"
    "    -group [get_clocks -include_generated_clocks -of_objects [get_pins -hier *U_Pgp3GthUsIp/gtwiz_userclk_tx_srcclk_out]] \\\n"
    "    -group [get_clocks -include_generated_clocks -of_objects [get_pins -hier *U_Pgp3GthUsIp/gtwiz_userclk_rx_srcclk_out]]\n")
pgp3_core = [
    "base/general/rtl/StdRtlPkg.vhd", "base/general/rtl/TextUtilPkg.vhd", "axi/axi-lite/rtl/AxiLitePkg.vhd",
    "axi/axi-stream/rtl/AxiStreamPkg.vhd", "axi/axi4/rtl/AxiPkg.vhd", "protocols/ssi/rtl/SsiPkg.vhd",
    "protocols/pgp/pgp3/core/rtl/Pgp3Pkg.vhd", "protocols/packetizer/rtl/AxiStreamPacketizer2Pkg.vhd",
    "base/crc/rtl/CrcPkg.vhd", "base/general/rtl/ArbiterPkg.vhd", "axi/axi-lite/rtl/AxiLiteCrossbar.vhd",
    "base/general/rtl/RegisterVector.vhd", "axi/axi-lite/rtl/AxiLiteAsync.vhd", "axi/bridge/rtl/AxiLiteToDrp.vhd",
    "protocols/pgp/pgp3/gthUs+/rtl/Pgp3GthUsIpWrapper.vhd", "protocols/packetizer/rtl/AxiStreamPacketizer2.vhd",
    "axi/axi-stream/rtl/AxiStreamMux.vhd", "protocols/pgp/pgp3/core/rtl/Pgp3TxProtocol.vhd",
    "protocols/pgp/pgp3/core/rtl/Pgp3Tx.vhd", "base/sync/rtl/SynchronizerOneShot.vhd",
    "base/sync/rtl/SynchronizerOneShotCnt.vhd", "base/sync/rtl/SynchronizerOneShotCntVector.vhd",
    "base/sync/rtl/SyncStatusVector.vhd", "base/sync/rtl/SyncClockFreq.vhd", "protocols/pgp/pgp3/core/rtl/Pgp3AxiL.vhd",
    "axi/axi-stream/rtl/AxiStreamDeMux.vhd", "base/general/rtl/Scrambler.vhd", "base/crc/rtl/Crc32Parallel.vhd",
    "base/ram/inferred/TrueDualPortRamInferred.vhd", "base/ram/inferred/LutRam.vhd", "base/ram/inferred/DualPortRam.vhd",
    "base/crc/rtl/Crc32.vhd", "axi/axi-stream/rtl/AxiStreamPipeline.vhd",
    "protocols/packetizer/rtl/AxiStreamDepacketizer2.vhd", "protocols/pgp/pgp3/core/rtl/Pgp3RxGearboxAligner.vhd",
    "base/ram/inferred/SimpleDualPortRamInferred.vhd", "base/ram/xilinx/SimpleDualPortRamXpm.vhd",
    "base/ram/rtl/SimpleDualPortRam.vhd", "base/fifo/rtl/FifoOutputPipeline.vhd", "base/sync/rtl/SynchronizerVector.vhd",
    "base/fifo/rtl/inferred/FifoWrFsm.vhd", "base/fifo/rtl/inferred/FifoRdFsm.vhd", "base/fifo/rtl/inferred/FifoAsync.vhd",
    "base/sync/rtl/SynchronizerFifo.vhd", "base/sync/rtl/RstSync.vhd", "protocols/pgp/pgp3/core/rtl/Pgp3RxEb.vhd",
    "base/sync/rtl/Synchronizer.vhd", "base/sync/rtl/SynchronizerEdge.vhd", "protocols/pgp/pgp3/core/rtl/Pgp3RxProtocol.vhd",
    "protocols/pgp/pgp3/core/rtl/Pgp3Rx.vhd", "protocols/pgp/pgp3/core/rtl/Pgp3Core.vhd",
    "protocols/pgp/pgp3/gthUs+/rtl/Pgp3GthUs.vhd"] + pgp3_xci
surf_project("surf_pgp3_gth_core", "Pgp3GthUs", pgp3_core, "pgp3_core.sdc", {"EN_PGP_MON_G": "true", "EN_DRP_G": "true"})
# PGP2fc on the GTY: user clocking outside the IP, the buffer bypass helper, CPLL ports
open(os.path.join(work, "pgp2fc.sdc"), "w").write(
    "create_clock -name txUsrClk -period 5.385 [get_ports txUsrClk]\n"
    "create_clock -name rxUsrClk -period 5.385 [get_ports rxUsrClk]\n"
    "create_clock -name stableClk -period 6.4 [get_ports stableClk]\n"
    "create_clock -name axilClk -period 6.4 [get_ports axilClk]\n"
    "create_clock -name gtUserRefClk -period 2.692 [get_ports gtUserRefClk]\n"
    "set_clock_groups -asynchronous -group txUsrClk -group rxUsrClk -group stableClk -group axilClk -group gtUserRefClk\n")
fc = "protocols/pgp/pgp2fc/gtyUltraScale+/"
surf_project("surf_pgp2fc_gty_wrapper", "Pgp2fcGtyCoreWrapper",
             surf[:3] + ["base/general/rtl/ArbiterPkg.vhd"] + surf[3:-1] +
             ["axi/axi-lite/rtl/AxiLiteCrossbar.vhd", "axi/axi-lite/rtl/AxiLiteMaster.vhd",
              "base/sync/rtl/SynchronizerFifo.vhd", "base/sync/rtl/SyncClockFreq.vhd", "base/sync/rtl/SyncStatusVector.vhd",
              "base/sync/rtl/SyncTrigRate.vhd", "axi/axi-lite/rtl/AxiDualPortRam.vhd",
              "xilinx/general/rtl/GtRxAlignCheck.vhd", fc + "rtl/Pgp2fcGtyCoreWrapper.vhd",
              fc + "ip/Pgp2fcGtyCore/Pgp2fcGtyCore.xci", fc + "ip/Pgp2fcGtyCore_refclk2x/Pgp2fcGtyCore_refclk2x.xci"],
             "pgp2fc.sdc")
# PGPv3 on 7-series GTX/GTP: the 7-series Transceivers Wizard (gtwizard), ports from the
# wrapper's VHDL component declarations (the XML .xci has no port list)
for typ, rates, gen in [("gtx7", ["3G", "6G", "10G"], {}),
                        ("gtp7", ["3G", "6G"], {"CLKIN_PERIOD_G": "2.56", "BANDWIDTH_G": '"OPTIMIZED"',
                                                "CLKFBOUT_MULT_G": "3", "CLKOUT0_DIVIDE_G": "12",
                                                "CLKOUT1_DIVIDE_G": "3", "CLKOUT2_DIVIDE_G": "6"})]:
    T = "Pgp3" + typ.capitalize()
    d = "protocols/pgp/pgp3/%s/" % typ
    extra = [d + "rtl/%sTxGearbox.vhd" % T, d + "rtl/%sRxGearbox.vhd" % T] if typ == "gtp7" else []
    open(os.path.join(work, typ + ".sdc"), "w").write(
        "create_clock -name stable -period 6.4 [get_ports stableClk]\n"
        "create_clock -name axil -period 8 [get_ports axilClk]\n"
        "create_clock -name txPll -period 3.103 [get_ports {txPllClk[*]}]\n"
        "# the receiver clocks are derived from the transceiver's RXOUTCLK\n"
        "set_clock_groups -asynchronous -group [get_clocks stable] -group [get_clocks axil] -group [get_clocks txPll] "
        "-group [get_clocks -include_generated_clocks -of_objects [get_pins -hier *U_%sIp*/gt0_rxoutclk_out]]\n" % T)
    surf_project("surf_pgp3_%s_wrapper" % typ, T + "IpWrapper",
                 surf[:-1] + extra + [d + "rtl/%sIpWrapper.vhd" % T] + [d + "ip/%sIp%s.xci" % (T, r) for r in rates],
                 typ + ".sdc", gen)
# SURF 10G Ethernet (MAC + PCS/PMA) on GTX/GTH 7 series (ten_gig_eth_pcs_pma), GTH UltraScale
# (ten_gig_eth_pcs_pma) and GTH/GTY UltraScale+ (xxv_ethernet): the files of each top from a
# small dependency resolver over surf (entity surf.X, component instances, use surf.pkg)
def surf_deps(top, prefer):
    ents, pkgs = {}, {}
    for root, _, fs in os.walk(sw):
        if "/tb" in root or "/sim" in root:
            continue
        for f in sorted(fs):
            if f.endswith(".vhd"):
                path = os.path.join(root, f)
                t = open(path, errors="replace").read()
                for m in re.finditer(r"^\s*entity\s+(\w+)\s+is", t, re.M | re.I):
                    ents.setdefault(m.group(1).lower(), []).append(path)
                for m in re.finditer(r"^\s*package\s+(\w+)\s+is", t, re.M | re.I):
                    pkgs.setdefault(m.group(1).lower(), path)
    def uses(path):
        t = re.sub(r"--.*", "", open(path, errors="replace").read())
        e = {x.lower() for x in re.findall(r"entity\s+surf\.(\w+)", t, re.I)}
        e |= {x.lower() for x in re.findall(r"^\s*\w+\s*:\s*(?:component\s+)?(\w+)\s*$\s*(?:generic|port)\s+map", t, re.I | re.M)}
        return e, {x.lower() for x in re.findall(r"use\s+surf\.(\w+)\.", t, re.I)}
    files, seen = [], set()
    def add_pkg(k):
        if k in seen or k not in pkgs:
            return
        seen.add(k)
        for kk in uses(pkgs[k])[1]:
            add_pkg(kk)
        if pkgs[k] not in files:
            files.append(pkgs[k])
    def add(e):
        if e in seen or e not in ents:
            return
        seen.add(e)
        # ruckus (Vivado 2019.1 or later) loads the real entity, a dummy only where none exists
        # (FifoXpm, not FifoXpmDummy; the Altera dummies)
        cand = sorted(ents[e], key=lambda c: ("/dummy/" in c, c))
        path = ([c for c in cand if prefer in c] or cand)[0]
        es, ks = uses(path)
        for k in sorted(ks):
            add_pkg(k)
        for x in sorted(es):
            add(x)
        if path not in files:
            files.append(path)
    add(top.lower())
    return [os.path.relpath(f, sw) for f in files]
tg = "ethernet/TenGigEthCore/"
def tg_sdc(name, core_port, groups):
    open(os.path.join(work, name + ".sdc"), "w").write(
        "create_clock -name core -period 6.4 [get_ports %s]\n"
        "create_clock -name axil -period 8 [get_ports axiLiteClk]\n"
        "create_clock -name dma -period 5 [get_ports dmaClk]\n"
        "set_clock_groups -asynchronous -group core -group axil -group dma %s\n" % (core_port, " ".join(
            "-group [get_clocks -of_objects [get_pins -hier *Core/%s]]" % g for g in groups)))
for name, top, d, xci, core_port, groups in [
        ("surf_tengig_gtx7", "TenGigEthGtx7", "gtx7/", "gtx7/ip/TenGigEthGtx7Core.xci", "phyClk", ["txoutclk", "rxrecclk_out"]),
        ("surf_tengig_gth7", "TenGigEthGth7", "gth7/", "gth7/ip/TenGigEthGth7Core.xci", "phyClk", ["txoutclk"]),
        ("surf_tengig_gthus", "TenGigEthGthUltraScale", "gthUltraScale/",
         "gthUltraScale/ip/TenGigEthGthUltraScale156p25MHzCore.xci", "coreClk", ["txoutclk", "rxrecclk_out"]),
        ("surf_tengig_gthusp", "TenGigEthGthUltraScale", "gthUltraScale+/",
         "gthUltraScale+/ip/TenGigEthGthUltraScale156p25MHzCore.xci", "coreClk", ["tx_mii_clk_0", "rx_clk_out_0"]),
        ("surf_tengig_gtyusp", "TenGigEthGtyUltraScale", "gtyUltraScale+/",
         "gtyUltraScale+/ip/TenGigEthGtyUltraScale156p25MHzCore.xci", "coreClk", ["tx_mii_clk_0", "rx_clk_out_0"])]:
    tg_sdc(name, core_port, groups)
    surf_project(name, top, surf_deps(top, "TenGigEthCore/" + d) + [tg + xci], name + ".sdc")
# 1G Ethernet MAC + PCS/PMA (gig_ethernet_pcs_pma): GTP7 core, its wrapper with the MMCM and the quad PLL,
# SGMII over UltraScale LVDS
ge = "ethernet/GigEthCore/"
open(os.path.join(work, "surf_gigeth_gtp7w.sdc"), "w").write(
    "create_clock -name gtclk -period 8 [get_ports gtClkP]\n"
    "create_clock -name axil -period 8 [get_ports axiLiteClk]\n"
    "create_clock -name dma -period 5 [get_ports dmaClk]\n"
    "set_clock_groups -asynchronous -group [get_clocks -include_generated_clocks gtclk] -group axil -group dma\n")
open(os.path.join(work, "surf_gigeth_gtp7.sdc"), "w").write(
    "create_clock -name sys125 -period 8 [get_ports sysClk125]\n"
    "create_generated_clock -name sys62 -source [get_ports sysClk125] -divide_by 2 [get_ports sysClk62]\n"
    "create_clock -name axil -period 8 [get_ports axiLiteClk]\n"
    "create_clock -name dma -period 5 [get_ports dmaClk]\n"
    "set_clock_groups -asynchronous -group {sys125 sys62} -group axil -group dma\n")
open(os.path.join(work, "surf_gigeth_lvds.sdc"), "w").write(
    "create_clock -name sgmii -period 1.6 [get_ports sgmiiClkP]\n"
    "create_clock -name axil -period 8 [get_ports axilClk]\n"
    "create_clock -name dma -period 5 [get_ports dmaClk]\n"
    "set_clock_groups -asynchronous -group [get_clocks -include_generated_clocks sgmii] -group axil -group dma\n")
for name, top, d, xci in [("surf_gigeth_gtp7w", "GigEthGtp7Wrapper", "gtp7/", "gtp7/ip/GigEthGtp7Core.xci"),
                          ("surf_gigeth_gtp7", "GigEthGtp7", "gtp7/", "gtp7/ip/GigEthGtp7Core.xci"),
                          ("surf_gigeth_lvds", "GigEthLvdsUltraScale", "lvdsUltraScale/",
                           "lvdsUltraScale/ip/GigEthLvdsUltraScaleCore.xci")]:
    surf_project(name, top, surf_deps(top, "GigEthCore/" + d) + [ge + xci], name + ".sdc")
# XAUI (xaui, shared logic in the core) on GTH UltraScale, GTH/GTY UltraScale+
xa = "ethernet/XauiCore/"
open(os.path.join(work, "surf_xaui.sdc"), "w").write(
    "create_clock -name gtclk -period 6.4 [get_ports gtClkP]\n"
    "create_clock -name stable -period 6.4 [get_ports stableClk]\n"
    "create_clock -name axil -period 8 [get_ports axiLiteClk]\n"
    "create_clock -name dma -period 5 [get_ports dmaClk]\n"
    "set_clock_groups -asynchronous -group gtclk -group stable -group axil -group dma "
    "-group [get_clocks -of_objects [get_pins -hier *Core/clk156_out]]\n")
for name, top, d, xci in [
        ("surf_xaui_gthus", "XauiGthUltraScaleWrapper", "gthUltraScale/",
         "gthUltraScale/ip/XauiGthUltraScale156p25MHz10GigECore.xci"),
        ("surf_xaui_gthusp", "XauiGthUltraScaleWrapper", "gthUltraScale+/",
         "gthUltraScale+/ip/XauiGthUltraScale156p25MHz10GigECore.xci"),
        ("surf_xaui_gtyusp", "XauiGtyUltraScaleWrapper", "gtyUltraScale+/",
         "gtyUltraScale+/ip/XauiGtyUltraScale156p25MHz10GigECore.xci")]:
    surf_project(name, top, surf_deps(top, "XauiCore/" + d) + [xa + xci], "surf_xaui.sdc")
# 100G Ethernet (cmac_usplus, CAUI-4, AXI4-Stream) with both reference clock configurations
ca = "ethernet/Caui4Core/gtyUltraScale+/ip/"
for name, period, gen in [("surf_caui4_161", "6.206", None), ("surf_caui4_156", "6.4", {"REFCLK_TYPE_G": '"156.25MHz"'})]:
    open(os.path.join(work, name + ".sdc"), "w").write(
        "create_clock -name stable -period 6.4 [get_ports stableClk]\n"
        "create_clock -name ref -period %s [get_ports gtRefClkP]\n"
        "set_clock_groups -asynchronous -group stable -group [get_clocks -include_generated_clocks ref] "
        "-group [get_clocks -include_generated_clocks -of_objects [get_pins -hier *U_CAUI4/gt_txusrclk2]] "
        "-group [get_clocks -of_objects [get_pins -hier *U_CAUI4/gt_rxusrclk2]]\n" % period)
    surf_project(name, "Caui4GtyIpWrapper", surf_deps("Caui4GtyIpWrapper", "Caui4Core/") +
                 [ca + "Caui4GtyIpCore161MHz.xci", ca + "Caui4GtyIpCore156MHz.xci"], name + ".sdc", gen)
# PGPv3/PGPv4 GTY wrapper at 25 Gb/s with the Clause 74 FEC (ieee802d3_clause74_fec, a JSON .xci) between
# the gearbox and the transceiver
open(os.path.join(work, "surf_pgp_gty_fec.sdc"), "w").write(
    "create_clock -name stable -period 6.4 [get_ports stableClk]\n"
    "create_clock -name axil -period 8 [get_ports axilClk]\n"
    "set_clock_groups -asynchronous -group stable -group axil "
    "-group [get_clocks -include_generated_clocks -of_objects [get_pins -hier *U_Pgp3GtyUsIp/gtwiz_userclk_tx_srcclk_out]] "
    "-group [get_clocks -include_generated_clocks -of_objects [get_pins -hier *U_Pgp3GtyUsIp/gtwiz_userclk_rx_srcclk_out]]\n")
surf_project("surf_pgp_gty_fec25", "Pgp3GtyUsIpWrapper", surf_deps("Pgp3GtyUsIpWrapper", "gtyUs+/") +
             sorted(os.path.relpath(x, sw) for x in glob.glob(os.path.join(sw, "protocols/pgp/pgp3/gtyUs+/ip/*/*.xci"))) +
             ["protocols/pgp/pgp4/gtyUs+/ip/Pgp4GtyUsIpFec/Pgp4GtyUsIpFec.xci"], "surf_pgp_gty_fec.sdc",
             {"EN_FEC_G": "true", "RATE_G": '"25.0Gbps"'})
# every Transceivers Wizard .xci of surf alone (the IP is the top)
gtx = []
for x in sorted(glob.glob(os.path.join(sw, "**", "*.xci"), recursive=True)):
    if "gtwizard_ultrascale" in open(x, errors="replace").read():
        gtx.append(x)
        n = "gtx_%d" % len(gtx)
        json.dump({"format": "opencdc-project", "version": 1, "name": n,
                   "top": os.path.splitext(os.path.basename(x))[0], "sources": [x]},
                  open(os.path.join(work, n + ".ocdc.json"), "w"), indent=1)
open(os.path.join(work, "gtx_count.txt"), "w").write(str(len(gtx)))
# microwatt for the ECP5-EVN board (Makefile: FPGA_TARGET=ECP5-EVN, synth_files + uart_files)
mw = os.path.join(work, "microwatt")
core = ("decode_types common wishbone_types fetch1 utils plrufn cache_ram icache predecode decode1 helpers "
        "insn_helpers control decode2 register_file cr_file crhelpers ppc_fx_insns rotator logical countbits "
        "multiply multiply-32s divider execute1 loadstore1 mmu dcache writeback core_debug core fpu pmu bitsort "
        "wishbone_arbiter wishbone_bram_wrapper sync_fifo wishbone_debug_master xics syscon gpio soc spi_rxtx "
        "spi_flash_ctrl").split()
# git.vhdl is generated by the Makefile from git.vhdl.in
open(os.path.join(work, "mw_git.vhdl"), "w").write(
    open(os.path.join(mw, "git.vhdl.in")).read().replace("@hash@", "f341bed306a9a7").replace("@dirty@", "0"))
mwsrc = ([os.path.join(mw, f + ".vhdl") for f in core] + [os.path.join(work, "mw_git.vhdl")] +
         [os.path.join(mw, f) for f in ["fpga/soc_reset.vhdl", "fpga/pp_fifo.vhd", "fpga/pp_soc_uart.vhd",
                                        "fpga/main_bram.vhdl", "nonrandom.vhdl", "fpga/clk_gen_ecp5.vhd",
                                        "fpga/top-generic.vhdl", "dmi_dtm_dummy.vhdl"]] +
         sorted(glob.glob(os.path.join(mw, "uart16550/*.v"))))
open(os.path.join(work, "mw.sdc"), "w").write("create_clock -name ext_clk -period 83.333 [get_ports ext_clk]\n")
json.dump({"format": "opencdc-project", "version": 1, "name": "microwatt", "top": "toplevel",
           "language": "verilog-2005", "sources": mwsrc, "includeDirs": [os.path.join(mw, "uart16550")],
           "parameters": {"MEMORY_SIZE": "8192",
                          "RAM_INIT_FILE": '"%s"' % os.path.join(mw, "hello_world/hello_world.hex"),
                          "RESET_LOW": "true", "CLK_INPUT": "12000000", "CLK_FREQUENCY": "40000000"},
           "constraints": ["mw.sdc"]},
          open(os.path.join(work, "microwatt.ocdc.json"), "w"), indent=1)
# microwatt for the Arty A7-35 (microwatt.core target arty_a7-35: filesets and parameters)
core = ("decode_types wishbone_types common fetch1 predecode decode1 helpers decode2 register_file cr_file crhelpers "
        "ppc_fx_insns sim_console logical countbits bitsort control execute1 fpu loadstore1 mmu dcache divider rotator "
        "pmu writeback insn_helpers core icache plrufn cache_ram core_debug utils wishbone_arbiter "
        "wishbone_debug_master wishbone_bram_wrapper soc xics gpio syscon sync_fifo spi_rxtx spi_flash_ctrl").split()
arty = ([os.path.join(mw, f + ".vhdl") for f in core] + [os.path.join(work, "mw_git.vhdl")] +
        [os.path.join(mw, f) for f in ["fpga/main_bram.vhdl", "fpga/soc_reset.vhdl", "fpga/pp_fifo.vhd",
                                       "fpga/pp_soc_uart.vhd", "fpga/pp_utilities.vhd", "nonrandom.vhdl",
                                       "xilinx-mult.vhdl", "xilinx-mult-32s.vhdl", "dmi_dtm_xilinx.vhdl",
                                       "fpga/clk_gen_plle2.vhd", "fpga/top-arty.vhdl",
                                       "litedram/generated/arty/litedram_core.v",
                                       "litedram/generated/arty/litedram-initmem.vhdl",
                                       "litedram/extras/litedram-wrapper-l2.vhdl",
                                       "liteeth/generated/arty/liteeth_core.v",
                                       "litesdcard/generated/xilinx.100e6/litesdcard_core.v"]] +
        [os.path.join(mw, "uart16550", f) for f in ["raminfr.v", "uart_receiver.v", "uart_regs.v", "uart_rfifo.v",
                                                    "uart_sync_flops.v", "uart_tfifo.v", "uart_top.v",
                                                    "uart_transmitter.v", "uart_wb.v"]])
arty_params = {"MEMORY_SIZE": "16384", "RAM_INIT_FILE": '"%s"' % os.path.join(mw, "fpga/firmware.hex"),
               "USE_LITEDRAM": "true", "USE_LITEETH": "true", "USE_LITESDCARD": "true", "NO_BRAM": "true",
               "SPI_FLASH_OFFSET": "3145728", "LOG_LENGTH": "512", "UART_IS_16550": "true", "HAS_UART1": "true",
               "HAS_FPU": "false", "HAS_BTC": "false", "USE_LCD": "false"}
def arty_project(name, sources):
    json.dump({"format": "opencdc-project", "version": 1, "name": name, "top": "toplevel", "language": "verilog-2005",
               "sources": sources, "includeDirs": [os.path.join(mw, "uart16550")], "parameters": arty_params,
               "constraints": [os.path.join(mw, "fpga/arty_a7.xdc")]},
              open(os.path.join(work, name + ".ocdc.json"), "w"), indent=1)
arty_project("microwatt_arty", arty)
# top-arty.vhdl drives ddram_clk_p_vec/ddram_clk_n_vec and uart1_txd twice (real multiple drivers,
# reported as IR-MULTIDRIVER); the corrected copy lets the analysis run to the end
top = open(os.path.join(mw, "fpga/top-arty.vhdl")).read()
for a, b in [("\tddram_clk_p_vec <= (others => ddram_clk_p);\n", "\tddram_clk_p <= ddram_clk_p_vec(0);\n"),
             ("\tddram_clk_n_vec <= (others => ddram_clk_n);\n", "\tddram_clk_n <= ddram_clk_n_vec(0);\n"),
             ("    uart1_txd <= '1';\n", "")]:
    assert a in top, a
    top = top.replace(a, b)
open(os.path.join(work, "mw_top_arty_fixed.vhdl"), "w").write(top)
arty_project("microwatt_arty_fixed",
             [os.path.join(work, "mw_top_arty_fixed.vhdl") if f.endswith("fpga/top-arty.vhdl") else f for f in arty])
# with the JTAG clock constrained (as --suggest-sdc proposes): no path needs review; the two
# errors are real (sys_reset releases the JTAG-domain registers; the DMI acknowledge is muxed before its synchronizer)
open(os.path.join(work, "mw_jtag.sdc"), "w").write(
    "create_clock -name tck -period 30 [get_pins {soc0/dtm/bscan/TCK}]\n"
    "set_clock_groups -asynchronous -group [get_clocks -include_generated_clocks sys_clk_pin] "
    "-group [get_clocks tck]\n")
j = json.load(open(os.path.join(work, "microwatt_arty_fixed.ocdc.json")))
j["name"] = "microwatt_arty_jtag"
j["constraints"].append("mw_jtag.sdc")
json.dump(j, open(os.path.join(work, "microwatt_arty_jtag.ocdc.json"), "w"), indent=1)
# Digilent IP cores with Vivado IP given as .xci
dl = os.path.join(work, "vivado-library/ip")
zs = os.path.join(dl, "Zmods/ZmodScopeController/src")
json.dump({"format": "opencdc-project", "version": 1, "name": "zmod_scope", "top": "ZmodScopeController",
           "sources": [os.path.join(zs, f) for f in ["PkgZmodADC.vhd", "SyncBase.vhd", "SyncAsync.vhd", "ResetBridge.vhd",
                                                     "HandshakeData.vhd", "ADI_SPI.vhd", "ConfigADC.vhd", "ConfigRelays.vhd",
                                                     "GainOffsetCalib.vhd", "DataPath.vhd", "ZmodScopeController.vhd",
                                                     "ZmodADC_SynchonizationFIFO/ZmodADC_SynchonizationFIFO.xci"]],
           "constraints": [os.path.join(zs, "ConstrZmodADC_ooc.xdc")]},
          open(os.path.join(work, "zmod_scope.ocdc.json"), "w"), indent=1)
mp = os.path.join(dl, "MIPI_CSI_2_RX/hdl")
json.dump({"format": "opencdc-project", "version": 1, "name": "mipi_csi2_rx", "top": "mipi_csi2_rx_top",
           "sources": [os.path.join(mp, f) for f in ["DebugLib.vhd", "SyncAsync.vhd", "SyncAsyncReset.vhd", "ECC.vhd",
                                                     "CRC16_behavioral.vhd", "SimpleFIFO.vhd", "LM.vhd", "LLP.vhd",
                                                     "MIPI_CSI2_Rx.vhd", "MIPI_CSI_2_RX_v1_0_S_AXI_LITE.vhd",
                                                     "MIPI_CSI2_RxTop.vhd", "cdc_fifo/cdc_fifo.xci",
                                                     "line_buffer/line_buffer.xci", "ila_rxclk/ila_rxclk.xci",
                                                     "ila_vidclk/ila_vidclk.xci", "ila_rxclk_lane/ila_rxclk_lane.xci"]],
           "constraints": [os.path.join(mp, "mipi_csi2_rx_ooc.xdc"), os.path.join(mp, "mipi_csi2_rx.xdc")]},
          open(os.path.join(work, "mipi_csi2_rx.ocdc.json"), "w"), indent=1)
# usb2device: USB 2.0 device with the AXI DMA (axi_dma, direct register mode, synchronous clocks: the three AXI clock
# ports are one clock, as PG021 requires) and FIFO/block RAM IP; the ULPI clock through an MMCM
ub = os.path.join(dl, "usb2device_v1_0/src")
open(os.path.join(work, "usb2device.sdc"), "w").write(
    "create_clock -name aclk -period 10 [get_ports {S_AXI_ACLK m_axi_mm2s_aclk m_axi_s2mm_aclk}]\n"
    "create_clock -name ulpi -period 16.667 [get_ports ulpi_clk]\n"
    "set_clock_groups -asynchronous -group aclk -group [get_clocks -include_generated_clocks ulpi]\n")
json.dump({"format": "opencdc-project", "version": 1, "name": "usb2device", "top": "top",
           "sources": sorted(glob.glob(os.path.join(ub, "*.vhd"))) + sorted(glob.glob(os.path.join(ub, "*", "*.xci"))),
           "constraints": ["usb2device.sdc", os.path.join(ub, "constrs_1.xdc")]},
          open(os.path.join(work, "usb2device.ocdc.json"), "w"), indent=1)
# every FIFO .xci of the library as its own top
fifos = []
for root, _, names in os.walk(dl):
    for n in sorted(names):
        if n.endswith(".xci"):
            path = os.path.join(root, n)
            text = open(path, encoding="utf-8", errors="replace").read()
            if 'spirit:name="fifo_generator"' in text or 'spirit:name="axis_data_fifo"' in text:
                fifos.append(path)
for k, path in enumerate(sorted(fifos)):
    name = os.path.splitext(os.path.basename(path))[0]
    json.dump({"format": "opencdc-project", "version": 1, "name": name, "top": name, "sources": [path]},
              open(os.path.join(work, "dl_fifo_%02d.ocdc.json" % k), "w"), indent=1)
open(os.path.join(work, "dl_fifo_count.txt"), "w").write(str(len(fifos)))
# Pmod IP cores: Vivado block design netlists whose IP is given as .xci (ports
# from the component file next to each .xci); Digilent's own IP (pmod_bridge,
# PWM) comes from the library as IP repository
for pm in ["PmodGPIO", "PmodSF3", "PmodCOLOR", "PmodBT2", "PmodAMP2"]:
    d = glob.glob(os.path.join(dl, "Pmods", pm + "_v1_*", "src"))[0]
    json.dump({"format": "opencdc-project", "version": 1, "name": pm, "top": pm,
               "sources": [os.path.join(d, pm + ".v")] + sorted(glob.glob(os.path.join(d, "*", "*.xci"))),
               "constraints": glob.glob(os.path.join(d, "*_ooc.xdc")), "ipRepositories": [dl]},
              open(os.path.join(work, pm.lower() + ".ocdc.json"), "w"), indent=1)
# Digilent's synchronizer example: its XDC constrains each synchronizer with
# current_instance, get_ports -scoped_to_current_instance and per-bit filters
sy = os.path.join(work, "vivado-library/module/synchronizers")
json.dump({"format": "opencdc-project", "version": 1, "name": "dl_sync_example", "top": "top",
           "sources": [os.path.join(sy, f) for f in ["SyncAsync.vhd", "SyncBase.vhd", "ResetBridge.vhd",
                                                     "HandshakeData.vhd", "example/top.vhd"]],
           "constraints": [os.path.join(sy, "example/top.xdc")]},
          open(os.path.join(work, "dl_sync_example.ocdc.json"), "w"), indent=1)
# open-logic interface synchronizer with its scoped constraints (get_ports
# -scoped_to_current_instance -of_objects <nets>)
intf = os.path.join(work, "open-logic/src/intf")
open(os.path.join(work, "olo_intf.sdc"), "w").write("create_clock -name clk -period 10 [get_ports Clk]\n")
json.dump({"format": "opencdc-project", "version": 1, "name": "olo_intf_sync", "top": "olo_intf_sync",
           "sources": [{"file": f, "library": "olo"} for f in files + [os.path.join(intf, "vhdl/olo_intf_sync.vhd")]],
           "parameters": {"Width_g": 4},
           "constraints": ["olo_intf.sdc", {"file": os.path.join(intf, "tcl/olo_intf_sync.tcl"), "ref": "olo_intf_sync"}]},
          open(os.path.join(work, "olo_intf_sync.ocdc.json"), "w"), indent=1)
# Digilent board demos with their Vivado IP
cm = os.path.join(work, "cmod-a7-gpio/src")
json.dump({"format": "opencdc-project", "version": 1, "name": "cmod_a7_gpio", "top": "GPIO_demo",
           "sources": [os.path.join(cm, "hdl", f) for f in ["debouncer.vhd", "RGB_controller.vhd", "UART_TX_CTRL.vhd",
                                                            "GPIO.vhd"]] + [os.path.join(cm, "ip/clk_wiz_0/clk_wiz_0.xci")],
           "constraints": [os.path.join(cm, "constraints/CmodA7_Master.xdc")]},
          open(os.path.join(work, "cmod_a7_gpio.ocdc.json"), "w"), indent=1)
nx = os.path.join(work, "nexys-a7-oob/src")
json.dump({"format": "opencdc-project", "version": 1, "name": "nexys_a7_oob", "top": "Nexys4DdrUserDemo",
           "sources": sorted(glob.glob(os.path.join(nx, "hdl/*.vhd"))) +
                      [os.path.join(nx, "ip", n, n + ".xci") for n in ["ClkGen", "BRAM_1", "Square_Root", "ddr"]],
           "constraints": [os.path.join(nx, "constraints/Nexys-A7-100T-Master.xdc")],
           "options": {"unknownModules": "blackbox"}},
          open(os.path.join(work, "nexys_a7_oob.ocdc.json"), "w"), indent=1)
EOF

check() { # project expected-regex
    local out
    out=$("$BIN/opencdc" analyze "$1" -q 2>&1 || true)
    # grep reads a here-string: with pipefail, `echo | grep -q` fails when grep
    # stops reading early. Use tr to avoid Bash 3.2 rescanning long reports.
    if grep -Eq "$2" <<<"$(printf '%s' "$out" | LC_ALL=C tr '\n' ' ')"; then
        echo "ok   $1: $(echo "$out" | grep -E '^CDC     :')"
    else
        echo "::error::$1 does not match '$2'"; echo "$out" | tail -30; fail=1
    fi
}
check olo_base_cc_bits.ocdc.json      "Summary : 0 error.*CDC     : 1 crossing path\(s\), 1 synchronized"
check olo_base_cc_pulse.ocdc.json     "Summary : 0 error.*CDC     : 5 crossing path\(s\), 5 synchronized"
check olo_base_cc_simple.ocdc.json    "Summary : 0 error.*CDC     : 6 crossing path\(s\), 6 synchronized"
check olo_base_cc_status.ocdc.json    "handshake x1.*Summary : 0 error.*CDC     : 11 crossing path\(s\), 11 synchronized"
check olo_base_cc_handshake.ocdc.json "handshake x1.*Summary : 0 error.*CDC     : 11 crossing path\(s\), 11 synchronized"
check olo_base_fifo_async.ocdc.json   "0 latches.*gray x2.*Summary : 0 error.*CDC     : 7 crossing path\(s\), 7 synchronized"
check surf_cm7_mmcm.ocdc.json         "Clocks  : 5.*reset-sync x3.*MMCME2_ADV.*Summary : 0 error.*CDC     : 3 crossing path\(s\), 3 synchronized"
check surf_cm7_pll.ocdc.json          "Clocks  : 5.*reset-sync x3.*PLLE2_ADV.*Summary : 0 error.*CDC     : 3 crossing path\(s\), 3 synchronized"
check surf_fifo_async.ocdc.json       "Summary : 0 error.*CDC     : 7 crossing path\(s\), 7 synchronized.*Rules   : 0 error violation\(s\), 0 warning violation\(s\), 0 path\(s\) at potential risk"
check surf_gty_qpll.ocdc.json         "GTYE4_COMMON.*Summary : 0 error\(s\), 0 warning\(s\)"
check microwatt.ocdc.json             "RTL     : 50 module bodies, 1217 registers.*0 latches.*CLKOP  \\[divider\\].*\\(40 MHz\\).*1217/1217 registers resolved.*EHXPLLL.*Summary : 0 error\\(s\\), 4 warning"
check microwatt_arty.ocdc.json        "IR-MULTIDRIVER.*ddram_clk_p_vec.*IR-MULTIDRIVER.*ddram_clk_n_vec.*IR-MULTIDRIVER.*uart1_txd.*Summary : 3 error\\(s\\), 2 warning"
check microwatt_arty_fixed.ocdc.json  "Clocks  : 8 \\(2445/2445 registers resolved\\).*bscan.TCK.*Summary : 0 error\\(s\\), 209 warning.*CDC     : 86 crossing path\\(s\\), 75 synchronized, 11 unsynchronized"
check microwatt_arty_jtag.ocdc.json   "hits: CDC-003 x5, CDC-004 x4, CDC-005 x2, CDC-006 x2.*CDC     : 86 crossing path\\(s\\), 75 synchronized, 11 unsynchronized.*Rules   : 10 error violation\\(s\\), 0 warning violation\\(s\\), 3 path\\(s\\) at potential risk, 61 path\\(s\\) need review"
check neorv32.ocdc.json               "Instances: 110.*RTL     : 77 module bodies, 7[0-9][0-9] registers.*0 latches.*Summary : 0 error"
# ADI_SPI.vhd instantiates IOBUF through unisim.vcomponents (declared since 0.41)
check zmod_scope.ocdc.json  "Clocks  : 6 \\(170/170 registers resolved\\).*async-fifo x1, handshake x1, reset-sync x6, two-flop x8.*IP 'ZmodADC_SynchonizationFIFO' \\(xilinx.com:ip:fifo_generator:13.2\\) modelled.*Summary : 0 error\\(s\\), 0 warning.*CDC     : 21 crossing path\\(s\\), 18 synchronized"
mipi_constraint_summary='warning\[VHDL-ASYNC-LOAD\].*warning\[CON-UNSUPPORTED-OPTION\].*Summary : 0 error\(s\), 2 warning'
if [[ "$(uname -s)" == Darwin ]]; then
    mipi_constraint_summary='warning\[VHDL-ASYNC-LOAD\].*Summary : 0 error\(s\), 1 warning'
fi
check mipi_csi2_rx.ocdc.json "Clocks  : 3 \\(94/94 registers resolved\\).*async-fifo x1, reset-sync x3, two-flop x5.*IP 'cdc_fifo'.*AXI-Stream.*IP 'line_buffer'.*IP 'ila_rxclk'.*${mipi_constraint_summary}.*CDC     : 12 crossing path\\(s\\), 11 synchronized, 1 unsynchronized"
# the I2C controller's "if start_xfer = '1' then ... else if rising_edge(clock_in)" (an asynchronous reset); the
# HDMI output delays name the clock of the Clocking Wizard's pin pll1/inst/plle2_adv_inst/CLKOUT1
# The original MIG XDC's through points require cells or pins absent from the RTL model.
mig_through_diagnostic='warning\[CON-UNSUPPORTED-OPTION\].*set_false_path: -through'
mig_multicycle_diagnostic=''
mig_warning_count=10
if [[ "$(uname -s)" == Darwin ]]; then
    mig_through_diagnostic='warning\[CON-UNMATCHED\].*REF_NAME == PHASER_IN_PHY.*info\[CON-UNMATCHED\]: set_false_path: -through matches no objects'
    mig_multicycle_diagnostic='.*REF_NAME == PHASER_OUT_PHY.*set_multicycle_path -through: no objects selected'
    mig_warning_count=18
fi
check CSI2Rx/vhdl_rx/examples/ov13850_demo/ov13850_demo.xpr "RTL     : 50 module bodies, 238 registers .* 0 latches, .* 0 unsupported construct\\(s\\).*Clocks  : 12 \\(238/238 registers resolved\\).*alias=dvi_bit_clock_dvi_pll .*period=1.35135ns.*IP 'ddr3_if' \\(xilinx.com:ip:mig_7series:4.0\\).*${mig_through_diagnostic}${mig_multicycle_diagnostic}.*Summary : 0 error\\(s\\), ${mig_warning_count} warning\\(s\\).*CDC     : 66 crossing path\\(s\\), 0 synchronized, 66 unsynchronized.*2 path\\(s\\) at potential risk, 64 path\\(s\\) need review"
check cmod_a7_gpio.ocdc.json "Clocks  : 2 \\(37/37 registers resolved\\).*alias=clk_out1_clk_wiz_0.*\\(100 MHz\\).*IP 'clk_wiz_0' \\(xilinx.com:ip:clk_wiz:6.0\\) modelled.*MMCM, input 12 MHz.*Summary : 0 error\\(s\\), 0 warning"
# The initialized overlay RAMs and sensor table supply constant read-only contents.
nexys_constraint_summary='warning\[CON-UNSUPPORTED-OPTION\].*warning\[CDC-UNDRIVEN\].*Summary : 0 error\(s\), 7 warning'
if [[ "$(uname -s)" == Darwin ]]; then
    nexys_constraint_summary='Summary : 0 error\(s\), 0 warning'
fi
check nexys_a7_oob.ocdc.json "Clocks  : 4 \\(383/383 registers resolved\\).*Inst_DDR.ui_clk  \\[divider\\] alias=mem_ui_clk alias=clk_pll_i.*\\(75.01 MHz\\).*IP 'ClkGen'.*IP 'BRAM_1'.*single-port ROM.*IP 'Square_Root'.*cordic.*IP 'ddr' \\(xilinx.com:ip:mig_7series:4.1\\) modelled.*DDR2 x16, native interface.*BUFG, MMCME2_ADV, XADC.*${nexys_constraint_summary}.*CDC     : 4 crossing path\\(s\\), 2 synchronized, 2 unsynchronized"
check pmodgpio.ocdc.json "Clocks  : 1 \\(10/10 registers resolved\\).*IP 'PmodGPIO_axi_gpio_0_0' \\(xilinx.com:ip:axi_gpio:2.0\\) modelled.*IP 'PmodGPIO_pmod_bridge_0_0' \\(digilentinc.com:ip:pmod_bridge:1.0\\) modelled.*from the IP repository.*top module 'pmod_concat'.*IP 'PmodGPIO_xlconcat_0_0'.*IP 'PmodGPIO_xlslice_0_0'.*Summary : 0 error\\(s\\), 0 warning.*CDC     : 0 crossing path"
check pmodsf3.ocdc.json  "Clocks  : 2 \\(51/51 registers resolved\\).*async-fifo x2, reset-sync x4.*IP 'PmodSF3_axi_quad_spi_0_0'.*asynchronous FIFOs.*Summary : 0 error\\(s\\), 0 warning.*CDC     : 10 crossing path\\(s\\), 10 synchronized, 0 unsynchronized"
# usb2device: the DMA in aclk with its registers; 4 case choices of 6 bits for a 7-bit selector (never match, a VHDL
# error that is reported as a warning); the 6 CDC-006 errors are HandshakeData's aReset, driven from one clock and
# used as the asynchronous reset in the other clock without a reset synchronizer
check usb2device.ocdc.json "Clocks  : 3 \\(750/750 registers resolved\\).*axi_dma:7.1.*synchronous clocks .C_PRMRY_IS_ACLK_ASYNC 0.*Control_Registers.vhd:404:17: warning.VHDL-LENGTH.: case choice has 6 element.s., the selector 7.*Summary : 0 error\\(s\\), 5 warning.*CDC     : 135 crossing path\\(s\\), 127 synchronized.*Rules   : 6 error violation"
check pmodcolor.ocdc.json "Clocks  : 1 \\(25/25 registers resolved\\).*IP 'PmodCOLOR_axi_iic_0_0' \\(xilinx.com:ip:axi_iic:2.0\\) modelled.*Summary : 0 error\\(s\\), 0 warning.*CDC     : 0 crossing path"
check pmodbt2.ocdc.json  "Clocks  : 1 \\(28/28 registers resolved\\).*IP 'PmodBT2_axi_uart16550_0_0' \\(xilinx.com:ip:axi_uart16550:2.0\\) modelled.*Summary : 0 error\\(s\\), 0 warning.*CDC     : 0 crossing path"
check pmodamp2.ocdc.json "Clocks  : 1 \\(39/39 registers resolved\\).*IP 'PmodAMP2_PWM_0_0' \\(digilentinc.com:IP:PWM:2.0\\) modelled.*top module 'PWM_v2_0'.*IR-MIXED-ASSIGN.*reg_data_out.*Summary : 0 error\\(s\\), 1 warning.*CDC     : 0 crossing path"
# Both handshake paths now resolve to the original D-pin exception on macOS.
if [[ "$(uname -s)" == Darwin ]]; then
    dl_through_summary='Summary : 0 error\(s\), 0 warning\(s\).*CDC     : 7 crossing path\(s\), 7 synchronized.*OneClk -> TwoClk \(asynchronous\): 5 path\(s\), 5 synchronized, 2 need review.*TwoClk -> OneClk \(asynchronous\): 2 path\(s\), 2 synchronized'
else
    dl_through_summary='Summary : 0 error\(s\), 0 warning.*CDC     : 7 crossing path\(s\), 7 synchronized.*OneClk -> TwoClk \(asynchronous\): 5 path\(s\), 5 synchronized, 4 need review'
fi
check dl_sync_example.ocdc.json "Clocks  : 2 \(17/17 registers resolved\).*${dl_through_summary}"
check olo_intf_sync.ocdc.json "Summary : 0 error\\(s\\), 0 warning"
# Transceivers Wizard models in SURF: the transceiver user clocks are clocks of their own
check surf_pgp3_gth_wrapper.ocdc.json "Clocks  : 6 \\(195/195 registers resolved\\).*IP 'Pgp3GthUsIp10G' \\(xilinx.com:ip:gtwizard_ultrascale:1.7\\) modelled.*GTHE4.*Summary : 0 error\\(s\\), 0 warning.*CDC     : 32 crossing path\\(s\\), 32 synchronized"
# the core: the 9 errors are genuine in SURF's configuration (pgpRxClk is the TX usrclk2)
check surf_pgp3_gth_core.ocdc.json    "Clocks  : 6 \\(2158/2158 registers resolved\\).*Summary : 0 error\\(s\\), 4 warning.*CDC     : 209 crossing path\\(s\\), 197 synchronized.*Rules   : 9 error violation"
check surf_pgp2fc_gty_wrapper.ocdc.json "Clocks  : 5 \\(459/459 registers resolved\\).*IP 'Pgp2fcGtyCore'.*user clocking outside the IP.*Summary : 0 error\\(s\\), 0 warning.*CDC     : 52 crossing path\\(s\\), 52 synchronized"
# ClockManager7's own DRP is left unconnected in SURF's wrapper (axilClk at its default '0'): CLK-CONSTANT
check surf_pgp3_gtx7_wrapper.ocdc.json "Clocks  : 6 \\(200/216 registers resolved\\).*IP 'Pgp3Gtx7Ip10G' \\(xilinx.com:ip:gtwizard:3.6\\) modelled.*gt0_rxoutclk_out 322.265625 MHz.*VHDL component declaration.*CLK-CONSTANT.*Summary : 0 error\\(s\\), 1 warning.*CDC     : 34 crossing path\\(s\\), 34 synchronized.*Rules   : 0 error violation\\(s\\), 0 warning violation\\(s\\), 9 path\\(s\\) at potential risk, 6 path\\(s\\) need review"
check surf_pgp3_gtp7_wrapper.ocdc.json "Clocks  : 6 \\(269/269 registers resolved\\).*IP 'Pgp3Gtp7Ip6G' \\(xilinx.com:ip:gtwizard:3.6\\) modelled.*7-series GTP.*gt0_rxoutclk_out 390.625 MHz.*Summary : 0 error\\(s\\), 0 warning.*CDC     : 43 crossing path\\(s\\), 43 synchronized"
# SURF 10G Ethernet: MAC + PCS/PMA IP. UltraScale: XGMII in txusrclk2 (PG068), phyClock is TXOUTCLK / 2
# through BUFG_GT DIV "001" (CLK312_BUFG_GT, DIV "000", is TXOUTCLK itself); the 3 CDC-002 are
# SURF's own one-flop captures of quasi-static reset flags (statusReg); UltraScale+: the 2 CDC-004
# are 'txRstdone and rxRstdone' combined before their synchronizer (TenGigEthGthUltraScaleRst)
check surf_tengig_gtx7.ocdc.json  "Clocks  : 5 \\(738/738 registers resolved\\).*ten_gig_eth_pcs_pma:6.0.*XGMII in coreclk.*Summary : 0 error\\(s\\), 0 warning.*CDC     : 51 crossing path\\(s\\), 51 synchronized.*Rules   : 0 error violation\\(s\\), 0 warning violation"
check surf_tengig_gth7.ocdc.json  "Clocks  : 4 \\(731/731 registers resolved\\).*Summary : 0 error\\(s\\), 0 warning.*CDC     : 51 crossing path\\(s\\), 51 synchronized"
check surf_tengig_gthus.ocdc.json "Clocks  : 6 \\(767/767 registers resolved\\).*CLK156_BUFG_GT.O  \\[divider\\] alias=txClockGt.*period=6.20606.*XGMII in txusrclk2.*Summary : 0 error\\(s\\), 0 warning.*CDC     : 53 crossing path\\(s\\), 50 synchronized.*Rules   : 0 error violation\\(s\\), 3 warning violation"
# with SURF's real FifoXpm (xpm_fifo_async / xpm_fifo_sync, as ruckus loads it, not FifoXpmDummy): 2 more
# CDC errors, FifoXpm's output pipeline in rd_clk reset by the write side's rst (FifoOutputPipeline, RST_ASYNC_G false)
check surf_tengig_gthusp.ocdc.json "Clocks  : 5 \\(649/649 registers resolved\\).*xxv_ethernet:2.5.*tx_mii_clk/rx_clk_out 156.25 MHz.*Summary : 0 error\\(s\\), 0 warning.*CDC     : 64 crossing path\\(s\\), 60 synchronized.*Rules   : 4 error violation"
check surf_tengig_gtyusp.ocdc.json "Clocks  : 5 \\(649/649 registers resolved\\).*xxv_ethernet:2.5.*Summary : 0 error\\(s\\), 0 warning.*CDC     : 64 crossing path\\(s\\), 60 synchronized.*Rules   : 4 error violation"
# 1G Ethernet: GMII in userclk2 (GTP7) or clk125_out derived from refclk625 by the IP's MMCM (LVDS).
# The AXI-Lite and MAC FIFO Gray pointers use packed synchronizer chains. ClockManager7's unconnected
# axilClk (default '0') leaves 34 wrapper registers constant.
check surf_gigeth_gtp7w.ocdc.json "Clocks  : 5 \\(690/724 registers resolved\\).*CLKOUT1 .*period=16ns.*gig_ethernet_pcs_pma:16.0.*GMII in userclk2.*CLK-UNUSED-INTERFACE.: 2 register.*GTPE2_COMMON.*CLK-CONSTANT.: 32 register.*Summary : 0 error\\(s\\), 1 warning.*CDC     : 50 crossing path\\(s\\), 50 synchronized.*Rules   : 0 error violation\\(s\\), 0 warning violation"
check surf_gigeth_gtp7.ocdc.json  "Clocks  : 4 \\(668/668 registers resolved\\).*Summary : 0 error\\(s\\), 0 warning.*CDC     : 50 crossing path\\(s\\), 50 synchronized.*Rules   : 0 error violation\\(s\\), 0 warning violation"
check surf_gigeth_lvds.ocdc.json  "Clocks  : 4 \\(653/653 registers resolved\\).*U_GigEthLvdsUltraScaleCore.clk125_out  \\[divider\\] alias=sysClk125.*period=8ns.*SGMII over UltraScale LVDS.*Summary : 0 error\\(s\\), 0 warning.*CDC     : 47 crossing path\\(s\\), 47 synchronized.*Rules   : 0 error violation\\(s\\), 0 warning violation"
# XAUI: XGMII and the transceiver status in clk156_out. GTH UltraScale uses inferred MAC FIFOs with
# synchronized Gray pointers. The two UltraScale+ errors come from FifoXpm's read-side pipeline reset.
check surf_xaui_gthus.ocdc.json  "Clocks  : 5 \\(578/578 registers resolved\\).*xaui:12.2.*XAUI, 4 lanes at 3.125 Gb/s, clk156_out 156.25 MHz.*Summary : 0 error\\(s\\), 0 warning.*CDC     : 16 crossing path\\(s\\), 16 synchronized.*Rules   : 0 error violation\\(s\\), 0 warning violation"
check surf_xaui_gthusp.ocdc.json "Clocks  : 5 \\(485/485 registers resolved\\).*xaui:12.3.*Summary : 0 error\\(s\\), 0 warning.*CDC     : 30 crossing path\\(s\\), 28 synchronized.*Rules   : 2 error violation"
check surf_xaui_gtyusp.ocdc.json "Clocks  : 5 \\(485/485 registers resolved\\).*xaui:12.3.*Summary : 0 error\\(s\\), 0 warning.*CDC     : 30 crossing path\\(s\\), 28 synchronized.*Rules   : 2 error violation"
# 100G: everything of the wrapper in gt_txusrclk2 (rx_clk is gt_txusrclk2) and the PLL's phyClk derived from it; the
# 16 constant registers are ClockManagerUltraScale's AxiLiteToDrp, whose axilClk SURF leaves unconnected
check surf_caui4_161.ocdc.json "Clocks  : 5 \\(389/405 registers resolved\\).*USE_REFCLK161MHz.U_CAUI4.gt_txusrclk2 .*period=3.10303ns.*U_Pll.CLKOUT0 .*master=Caui4GtyIpWrapper.USE_REFCLK161MHz.U_CAUI4.gt_txusrclk2.*cmac_usplus:3.1.*gt_ref_clk_out 161.1328125 MHz.*CLK-CONSTANT.: 16 register.*Summary : 0 error\\(s\\), 1 warning.*CDC     : 2 crossing path\\(s\\), 2 synchronized.*Rules   : 0 error violation\\(s\\), 0 warning violation"
check surf_caui4_156.ocdc.json "Clocks  : 5 \\(389/405 registers resolved\\).*USE_REFCLK156MHz.U_CAUI4.gt_txusrclk2 .*Summary : 0 error\\(s\\), 1 warning.*CDC     : 2 crossing path\\(s\\), 2 synchronized.*Rules   : 0 error violation\\(s\\), 0 warning violation"
# the FEC's encoder in the TX user clock and its decoder in the RX user clock, as the gearbox around it: no new crossing
check surf_pgp_gty_fec25.ocdc.json "Clocks  : 6 \\(216/216 registers resolved\\).*GTYE4, line rate 25.0 Gb/s.*ieee802d3_clause74_fec:1.0.*Summary : 0 error\\(s\\), 0 warning.*CDC     : 32 crossing path\\(s\\), 32 synchronized.*Rules   : 0 error violation\\(s\\), 0 warning violation"
n=$(cat gtx_count.txt)
[ "$n" = 30 ] || { echo "::error::expected 30 Transceivers Wizard .xci files in surf, found $n"; fail=1; }
for f in gtx_*.ocdc.json; do
    out=$("$BIN/opencdc" analyze "$f" -q 2>&1 || true)
    if ! grep -q "FE-XCI-MODEL" <<<"$out" || ! grep -q "Summary : 0 error" <<<"$out"; then
        echo "::error::$f: Transceivers Wizard .xci not modelled"; echo "$out" | tail -10; fail=1
    fi
done
echo "ok   $n surf Transceivers Wizard .xci models"
# each FIFO .xci alone: modelled; with independent clocks an asynchronous FIFO
n=$(cat dl_fifo_count.txt)
[ "$n" = 13 ] || { echo "::error::expected 13 FIFO .xci files in vivado-library, found $n"; fail=1; }
for f in dl_fifo_*.ocdc.json; do
    out=$("$BIN/opencdc" analyze "$f" -q 2>&1 || true)
    if ! grep -q "FE-XCI-MODEL" <<<"$out" || ! grep -q "Summary : 0 error" <<<"$out"; then
        echo "::error::$f: FIFO .xci not modelled"; echo "$out" | tail -10; fail=1
    elif grep -q "independent clocks" <<<"$out" && ! grep -q "async-fifo x1" <<<"$out"; then
        echo "::error::$f: independent-clock FIFO not recognized as an asynchronous FIFO"; fail=1
    fi
done
echo "ok   $n Digilent FIFO .xci models"
exit $fail
