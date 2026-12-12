"""A synchronized qualifier must belong to a compatible receiver clock family."""
import json
from pathlib import Path
import subprocess
import sys


def design(language, packed, delayed, negative, mode, style):
    first = ("s[0]" if language == "verilog" else "s(0)") if packed else "s1"
    last = ("s[1]" if language == "verilog" else "s(1)") if packed else "s2"
    clock = "clk_b" if mode == "capture" else "sample_clock" if mode == "mixed" else "clk_c"
    control = "delay" if delayed else last
    if language == "verilog":
        text = "module top(input clk_a,clk_b,clk_c,sel,v,input [7:0] d,output reg [7:0] q,output reg monitor);reg [7:0] data;reg valid,delay;\n"
        text += "reg [1:0] s;\n" if packed else "reg s1,s2;\n"
        if mode == "mixed":
            text += "wire sample_clock=sel ? clk_b : clk_c;\n"
        text += "always @(posedge clk_a)begin data<=d;valid<=v;end\n"
        edge = "negedge" if negative else "posedge"
        text += f"always @({edge} {clock})begin {first}<=valid;{last}<={first};monitor<={last};end\n"
        if delayed:
            text += f"always @(posedge clk_b)delay<={last};\n"
        if style == "mask":
            text += "always @(posedge clk_b)q<=data & {8{" + control + "}};\n"
        else:
            text += f"always @(posedge clk_b)if({control})q<=data;"
            if style != "hold":
                text += "else q<=" + ("8'hff" if style == "ones" else "8'h00") + ";"
        return text + "\nendmodule\n"

    text = "library ieee;use ieee.std_logic_1164.all;entity top is port(clk_a,clk_b,clk_c,sel,v:in std_logic;d:in std_logic_vector(7 downto 0);q:out std_logic_vector(7 downto 0);monitor:out std_logic);end;architecture rtl of top is\n"
    text += "signal data:std_logic_vector(7 downto 0);signal valid,delay:std_logic;\n"
    text += "signal s:std_logic_vector(1 downto 0);\n" if packed else "signal s1,s2:std_logic;\n"
    if mode == "mixed":
        text += "signal sample_clock:std_logic;\n"
    text += "begin\n"
    if mode == "mixed":
        text += "sample_clock<=clk_b when sel='1' else clk_c;\n"
    text += "process(clk_a)begin if rising_edge(clk_a)then data<=d;valid<=v;end if;end process;\n"
    edge = "falling_edge" if negative else "rising_edge"
    text += f"process({clock})begin if {edge}({clock})then {first}<=valid;{last}<={first};monitor<={last};end if;end process;\n"
    if delayed:
        text += f"process(clk_b)begin if rising_edge(clk_b)then delay<={last};end if;end process;\n"
    text += "process(clk_b)begin if rising_edge(clk_b)then "
    if style == "mask":
        text += f"q<=data and (7 downto 0 => {control});"
    else:
        text += f"if {control}='1'then q<=data;"
        if style != "hold":
            text += f"else q<=(others=>'{int(style == 'ones')}');"
        text += "end if;"
    return text + "end if;end process;end;\n"


def constraints(mode):
    text = "create_clock -name A -period 10 [get_ports clk_a]\ncreate_clock -name B -period 13 [get_ports clk_b]\n"
    text += "create_generated_clock -name C -source [get_ports clk_b] -divide_by 2 [get_ports clk_c]\n" if mode == "generated" else "create_clock -name C -period 17 [get_ports clk_c]\n"
    text += "set_clock_groups -asynchronous -group A -group B -group C\n" if mode in ["independent", "mixed"] else "set_clock_groups -asynchronous -group A -group {B C}\n"
    return text + "set_input_delay -clock A 0 [get_ports d v]\nset_input_delay -clock B 0 [get_ports sel]\n"


def run(exe, work):
    work.mkdir(parents=True, exist_ok=True)
    cases = []
    for language, suffix in [("verilog", "v"), ("vhdl", "vhd")]:
        for packed in [False, True]:
            for delayed in [False, True]:
                for negative in [False, True]:
                    for mode in ["capture", "independent", "unknown", "generated", "mixed"]:
                        for style in ["hold", "zero", "ones", "mask"]:
                            name = f"{language}_{int(packed)}_{int(delayed)}_{int(negative)}_{mode}_{style}"
                            folder = work / name
                            folder.mkdir(exist_ok=True)
                            (folder / f"top.{suffix}").write_text(design(language, packed, delayed, negative, mode, style))
                            (folder / "clocks.sdc").write_text(constraints(mode))
                            project = folder / "project.ocdc.json"
                            project.write_text(json.dumps(dict(format="opencdc-project", version=1, top="top", sources=[f"top.{suffix}"], constraints=["clocks.sdc"])))
                            qualified = mode in ["capture", "generated"]
                            exits = {}
                            for strict in [False, True]:
                                label = "strict" if strict else "ordinary"
                                report = folder / (label + ".json")
                                args = [str(exe), "analyze", str(project), "--quiet", "--json", str(report)]
                                if strict:
                                    args += ["--require-clean", "--html", str(folder / "report.html")]
                                result = subprocess.run(args, capture_output=True, text=True, timeout=30)
                                (folder / (label + ".log")).write_text(result.stdout + result.stderr)
                                document = json.loads(report.read_text())
                                payload = next(p for p in document["cdc"]["paths"] if p["sourceRegister"] == "top.data" and p["destinationRegister"] == "top.q" and p["pin"] == "data")
                                expected = (5 if strict else 0) if qualified else 3
                                assert result.returncode == expected, (name, label, result.returncode, expected, result.stdout, result.stderr)
                                assert (payload["synchronizerType"] == "qualified-data") == qualified, (name, label, payload)
                                if qualified:
                                    assert payload["synchronizerStatus"] == "protocol-unverified" and payload["unverifiedConditions"], (name, payload)
                                    control_trace = payload["qualifierControl"]
                                    root = "top.s[1]" if packed else "top.s2"
                                    assert control_trace["complete"] and control_trace["root"]["register"] == root, (name, control_trace)
                                    assert control_trace["root"]["clock"] == ("B" if mode == "capture" else "C"), (name, control_trace)
                                    assert control_trace["root"]["edge"] == ("falling" if negative else "rising"), (name, control_trace)
                                    links = control_trace["dependencies"]
                                    if delayed:
                                        assert any(l["source"]["register"] == root and l["target"]["register"] == "top.delay" and l["pin"] == "data" and l["direct"] for l in links), (name, links)
                                        assert any(l["source"]["register"] == "top.delay" and l["target"]["register"].startswith("top.q[") for l in links), (name, links)
                                        assert not any(l["source"]["register"] == root and l["target"]["register"].startswith("top.q[") for l in links), (name, links)
                                    else:
                                        assert links and all(l["source"]["register"] == root for l in links), (name, links)
                                    assert "Qualifier control dependencies" in (folder / "report.html").read_text() if strict else True
                                else:
                                    assert "qualifierControl" not in payload, (name, payload)
                                    assert any(h["rule"] == "CDC-003" and h["status"] == "violation" for h in payload["ruleHits"]), (name, payload)
                                if strict:
                                    assert document["acceptance"]["policyVersion"] == 291 and not document["acceptance"]["passed"]
                                exits[label] = result.returncode
                            cases.append(dict(name=name, language=language, packed=packed, delayed=delayed, negative=negative, mode=mode, style=style, qualified=qualified, exits=exits))
    (work / "verified.json").write_text(json.dumps(dict(projects=len(cases), runs=len(cases)*2, cases=cases), indent=2) + "\n")
    print(f"Verified {len(cases)} qualifier capture-clock projects / {len(cases)*2} runs: capture, independent, unknown, generated, mixed, packed, retimed, both edges and strict codes")


if __name__ == "__main__":
    run(*(Path(arg) for arg in sys.argv[1:]))
