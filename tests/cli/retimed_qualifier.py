"""Retimed control covers lowered data gating; protocol timing stays unverified."""
import json
from pathlib import Path
import subprocess
import sys


def design(language, form, depth, kind, style):
    def stage(n):
        if form == "packed":
            return f"delay[{n}]" if language == "verilog" else f"delay({n})"
        return f"delay{n}"

    control = stage(depth - 1) if depth else "v2"
    if language == "verilog":
        text = "module top(input clk_a,clk_b,rst,bypass,input [7:0] d,input v,output reg [7:0] q,output reg monitor);\n"
        text += "reg [7:0] data;reg valid,v1,v2;\n"
        if depth:
            text += f"reg [{depth-1}:0] delay;\n" if form == "packed" else "reg " + ",".join(stage(n) for n in range(depth)) + ";\n"
        text += "always @(posedge clk_a)begin data<=d;valid<=v;end\n"
        text += "always @(posedge clk_b)begin v1<=valid;v2<=v1;monitor<=v2;end\n"
        for n in range(depth):
            clock = "posedge clk_a" if kind == "foreign" else "negedge clk_b" if kind == "opposite" else "posedge clk_b"
            value = "v2" if n == 0 else stage(n-1)
            if n == 0 and kind == "bypass":
                value += "|bypass"
            text += f"always @({clock}) "
            if n == 0 and kind in ["clear", "preset"]:
                text += f"if(rst){stage(n)}<=1'b{int(kind == 'preset')};else "
            text += f"{stage(n)}<={value};\n"
        if style in ["mask", "partial", "data-bypass"]:
            if style == "partial":
                expression = "{data[7:4],(data[3:0] & {4{" + control + "}})}"
            elif style == "data-bypass":
                expression = "(data & {8{" + control + "}})|(data & {8{bypass}})"
            else:
                expression = "data & {8{" + control + "}}"
            text += "always @(posedge clk_b)q<=" + expression + ";\n"
        else:
            text += f"always @(posedge clk_b)if({control})q<=data;"
            if style != "hold":
                text += "else q<=" + ("8'hff" if style == "ones" else "8'h00") + ";"
        return text + "\nendmodule\n"

    text = "library ieee;use ieee.std_logic_1164.all;entity top is port(clk_a,clk_b,rst,bypass:in std_logic;d:in std_logic_vector(7 downto 0);v:in std_logic;q:out std_logic_vector(7 downto 0);monitor:out std_logic);end;architecture rtl of top is\n"
    text += "signal data:std_logic_vector(7 downto 0);signal valid,v1,v2:std_logic;\n"
    if depth:
        text += f"signal delay:std_logic_vector({depth-1} downto 0);\n" if form == "packed" else "signal " + ",".join(stage(n) for n in range(depth)) + ":std_logic;\n"
    text += "begin\nprocess(clk_a)begin if rising_edge(clk_a)then data<=d;valid<=v;end if;end process;\n"
    text += "process(clk_b)begin if rising_edge(clk_b)then v1<=valid;v2<=v1;monitor<=v2;end if;end process;\n"
    for n in range(depth):
        clock = "clk_a" if kind == "foreign" else "clk_b"
        edge = "falling_edge" if kind == "opposite" else "rising_edge"
        value = "v2" if n == 0 else stage(n-1)
        if n == 0 and kind == "bypass":
            value += " or bypass"
        text += f"process({clock})begin if {edge}({clock})then "
        reset = n == 0 and kind in ["clear", "preset"]
        if reset:
            text += f"if rst='1' then {stage(n)}<='{int(kind == 'preset')}';else "
        text += f"{stage(n)}<={value};"
        if reset:
            text += "end if;"
        text += "end if;end process;\n"
    text += "process(clk_b)begin if rising_edge(clk_b)then "
    if style in ["mask", "partial", "data-bypass"]:
        if style == "partial":
            text += f"q<=data(7 downto 4) & (data(3 downto 0) and (3 downto 0 => {control}));"
        elif style == "data-bypass":
            text += f"q<=(data and (7 downto 0 => {control})) or (data and (7 downto 0 => bypass));"
        else:
            text += f"q<=data and (7 downto 0 => {control});"
    else:
        text += f"if {control}='1'then q<=data;"
        if style != "hold":
            text += f"else q<=(others=>'{int(style == 'ones')}');"
        text += "end if;"
    return text + "end if;end process;end;\n"


def run(exe, work):
    work.mkdir(parents=True, exist_ok=True)
    cases, failures = [], []
    for language, suffix in [("verilog", "v"), ("vhdl", "vhd")]:
        for form in ["words", "packed"]:
            for depth in [0, 1, 2, 3]:
                kinds = ["plain"] if depth == 0 else ["plain", "clear", "preset", "bypass", "foreign", "opposite"]
                for kind in kinds:
                    styles = ["hold", "zero", "ones", "mask"]
                    if depth == 1 and kind == "plain":
                        styles += ["partial", "data-bypass"]
                    for style in styles:
                        name = f"{language}_{form}_{depth}_{kind}_{style}"
                        folder = work / name
                        folder.mkdir(exist_ok=True)
                        (folder / f"top.{suffix}").write_text(design(language, form, depth, kind, style))
                        (folder / "clocks.sdc").write_text("create_clock -name A -period 10 [get_ports clk_a]\ncreate_clock -name B -period 13 [get_ports clk_b]\nset_clock_groups -asynchronous -group A -group B\nset_input_delay -clock A 0 [get_ports d v]\nset_input_delay -clock B 0 [get_ports rst bypass]\n")
                        project = folder / "project.ocdc.json"
                        project.write_text(json.dumps(dict(format="opencdc-project", version=1, top="top", sources=[f"top.{suffix}"], constraints=["clocks.sdc"])))
                        qualified = depth <= 2 and kind in ["plain", "clear"] and style not in ["partial", "data-bypass"]
                        for strict in [False, True]:
                            mode = "strict" if strict else "ordinary"
                            report = folder / (mode + ".json")
                            args = [str(exe), "analyze", str(project), "--quiet", "--json", str(report)]
                            if strict:
                                args += ["--require-clean", "--html", str(folder / "report.html")]
                            result = subprocess.run(args, capture_output=True, text=True, timeout=30)
                            (folder / (mode + ".log")).write_text(result.stdout + result.stderr)
                            document = json.loads(report.read_text())
                            payload = next(p for p in document["cdc"]["paths"] if p["sourceRegister"] == "top.data" and p["destinationRegister"] == "top.q")
                            expected = (5 if strict else 0) if qualified else 3
                            good = result.returncode == expected and (payload["synchronizerType"] == "qualified-data") == qualified
                            if qualified:
                                good &= payload["synchronizerStatus"] == "protocol-unverified" and bool(payload["unverifiedConditions"])
                                trace = payload["qualifierControl"]
                                assert trace["complete"] and trace["root"]["register"] == "top.v2", (name, trace)
                                assert trace["root"]["clock"] == "B", (name, trace)
                                links = trace["dependencies"]
                                stages = [f"top.delay[{n}]" if form == "packed" and depth > 1 else f"top.delay{n}" if form != "packed" else "top.delay" for n in range(depth)]
                                previous = "top.v2"
                                for stage in stages:
                                    assert any(l["source"]["register"] == previous and l["target"]["register"] == stage and l["pin"] == "data" for l in links), (name, stage, links)
                                    previous = stage
                                assert any(l["source"]["register"] == previous and l["target"]["register"].startswith("top.q[") for l in links), (name, links)
                                if depth:
                                    assert not any(l["source"]["register"] == "top.v2" and l["target"]["register"].startswith("top.q[") for l in links), (name, links)
                            else:
                                assert "qualifierControl" not in payload, (name, payload)
                            if strict:
                                good &= document["acceptance"]["policyVersion"] == 291 and not document["acceptance"]["passed"]
                            if not good:
                                failures.append(dict(name=name, mode=mode, actualExit=result.returncode, expectedExit=expected, type=payload["synchronizerType"]))
                        cases.append(dict(name=name, language=language, form=form, depth=depth, kind=kind, style=style, qualified=qualified))
    (work / "verified.json").write_text(json.dumps(dict(projects=len(cases), runs=len(cases)*2, cases=cases, failures=failures), indent=2) + "\n")
    assert not failures, (len(failures), failures[:12])
    print(f"Verified {len(cases)} retimed qualifier projects / {len(cases)*2} CLI runs: hold, clear, preset, mask, depth, resets, bypass, domains and strict codes")


if __name__ == "__main__":
    run(*(Path(arg) for arg in sys.argv[1:]))
