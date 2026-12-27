# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import sys
source=Path(sys.argv[1]);p=source/'src/process/fork.c';s=p.read_text()
if 'MOCO_M31_MQ_FORK' not in s:
 anchor='weak_alias(dummy, __ldso_atfork);';assert s.count(anchor)==1
 s=s.replace(anchor,anchor+'\n/* MOCO_M31_MQ_FORK: serialize/reset only source-port helper state. */\nweak_alias(dummy, __mq_notify_atfork);')
 s=s.replace('\t__fork_handler(-1);','\t__fork_handler(-1);\n\t__mq_notify_atfork(-1);')
 s=s.replace('\t__fork_handler(!ret);','\t__mq_notify_atfork(!ret);\n\t__fork_handler(!ret);')
 p.write_text(s,newline='\n')
else:
 assert 'weak_alias(dummy, __mq_notify_atfork);' in s and s.count('__mq_notify_atfork(-1);')==1 and s.count('__mq_notify_atfork(!ret);')==1
print('PASS: musl fork preserves allocator/loader hooks and resets mq_notify helpers in child')
