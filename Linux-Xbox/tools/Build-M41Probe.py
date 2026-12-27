from pathlib import Path
import importlib.util

p=Path(__file__).resolve().parents[1];repo=p.parent
spec=importlib.util.spec_from_file_location('fixture_builder',Path(__file__).with_name('Build-Elf32Probe.py'))
builder=importlib.util.module_from_spec(spec);spec.loader.exec_module(builder)
builder.build_fixture(repo/'MoCoLinux/src/colinux/os/uwp/user/programs/m41_probe.S',p/'Assets/LinuxM41','m41fixture',('m41_gs0','m41_fault','m41_return','m41_ud2'))
(p/'Assets/LinuxM41/NOTICE.txt').write_text('M41 native i386/GS:0 feasibility fixture. GPL-2.0-or-later. Source: MoCoLinux/src/colinux/os/uwp/user/programs/m41_probe.S\nContains a deliberate UD2 entry for an isolated, checkpointed test. May end the process. No emulator or distribution code.\n')
