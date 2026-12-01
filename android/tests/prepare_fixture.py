#!/usr/bin/env python3
"""Convert the previously extracted communications.jsonl to Java replay fixture."""
import json,sys
for line in open(sys.argv[1],encoding='utf-8'):
    r=json.loads(line)
    tx=r['direction']=='phone_to_device'
    uuid='6e400004-b5a3-f393-e0a9-e50e24dcca9e' if tx else '6e400003-b5a3-f393-e0a9-e50e24dcca9e'
    if r['uuid']==uuid and r['value_hex']:
        print(r['session'],'tx' if tx else 'rx',r['epoch_us']//1000,r['value_hex'],sep='\t')
