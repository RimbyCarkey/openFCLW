#!/usr/bin/env python3
"""Replay both physical Lab captures through the firmware scene interpreter on the host."""
from collections import defaultdict
import hashlib
import json
from pathlib import Path
import runpy
import sys
import tempfile

HERE = Path(__file__).resolve().parent
audit = runpy.run_path(str(HERE / 'display-candidate-audit.py'))
fixture = runpy.run_path(str(HERE / 'scene-cache-test.py'))


def rows(path):
    return [json.loads(line) for line in path.read_text().splitlines()]


def replay(trial, directory, cached, hack_assets=None, hybrid_menu=False):
    class Trace(audit['DisplayTrace']):
        def __init__(self, sides):
            super().__init__(sides)
            self.lenses = {}
            self.cost = defaultdict(lambda: [0, 0])
            self.commands = defaultdict(list)
            self.start = {}
            self.local_items = defaultdict(list)

        def write(self, handle, tpl):
            _, link = self.links[handle]
            if tpl[8] & 128 and link not in self.start:
                self.start[link] = self.unix_ms
            super().write(handle, tpl)

        def record_body(self, side, link, message, body, fragments):
            if link not in self.lenses:
                self.lenses[link] = fixture['Lens'](directory, side, cached=cached, hack_assets=hack_assets)
            status = self.lenses[link].record(body)
            self.cost[link][0] += len(fragments)
            self.cost[link][1] += sum(fragments)
            if body[0] in (31, 32, 33, 34, 35, 36):
                self.commands[link].append((body[0], status, message))
            if body[0] == 35 and status == 1:
                self.local_items[link].extend((body[i], body[i + 1]) for i in range(2, len(body), 7))
            if body == b'\x1c' and status == 2:
                pixels = self.lenses[link].visible()
                self.presents[side].append({
                    'message': message, 'checksum': audit['fnv1a'](pixels),
                    'pixel_sha256': hashlib.sha256(pixels).hexdigest(),
                    'att_writes': self.cost[link][0], 'att_value_bytes': self.cost[link][1],
                    'cache_commands': self.commands[link], 'menu_assets': self.local_items.pop(link, []), 'link': link,
                    'first_write_unix_ms': self.start.pop(link),
                })
                del self.cost[link], self.commands[link]

    trace = audit['read_capture'](trial, Trace)
    work = {r['event']: r for r in rows(trial / 'workload.jsonl')}
    wire = rows(trial / 'wire.jsonl')
    result = {}
    phases = ['initial_frame', 'first_home_wake', 'grid', 'home_after_grid', 'second_home_wake']
    if hybrid_menu:
        phases = ['initial_frame', 'cold', 'dismissed', 'warm']
    elif hack_assets:
        phases = [f'{source}_{page}' for source in ('flat', 'cache', 'local') for page in range(2)]
    elif cached:
        phases.extend(('grid_reopened', 'home_after_grid_reopen'))
    for phase in phases:
        result[phase] = {}
        event = work[phase]
        for side, mark in event['present'].items():
            acks = [a for a in wire if a['event']=='ack_trace_notification' and a['side']==side
                    and a['message']==mark['message'] and a['size']==1 and a['checksum']==12877
                    and abs(a['unix_ms']-mark['phone_ms'])<=500]
            assert len(acks) == 1, (phase, side, 'PRESENT not identified on HCI')
            frame, = [frame for frame in trace.presents[side] if frame['message']==mark['message']
                      and frame['link']==acks[0]['link'] and (hybrid_menu and phase in ('cold', 'warm')
                          or frame['checksum']==event['checksums'][side])]
            frame['ack_unix_ms'] = acks[0]['unix_ms']
            result[phase][side] = frame
            for op, status, message in frame['cache_commands']:
                if op == 32 and status == 4:
                    assert any(a['event']=='ack_trace_notification' and a['side']==side
                               and a['message']==message and a['link']==frame['link'] and a['size']==0
                               for a in wire), 'Missing physical cache miss reply'
    if hybrid_menu:
        for side in ('left', 'right'):
            cold, warm = (result[phase][side] for phase in ('cold', 'warm'))
            assert cold['pixel_sha256'] == warm['pixel_sha256'], side
            assert result['initial_frame'][side]['pixel_sha256'] == result['dismissed'][side]['pixel_sha256'], side
            assert len({stereo[side]['link'] for stereo in result.values()}) == 1
            assert [op for op, status, _ in cold['cache_commands'] if status == 1] == [36, 35]
            assert [op for op, status, _ in warm['cache_commands'] if status == 1] == [32]
            assert (0, 2) in cold['menu_assets'] and (1, 7) in cold['menu_assets'] and not warm['menu_assets']
    elif hack_assets:
        for phase, stereo in result.items():
            kind, page = phase.split('_')
            reference = hashlib.sha256(fixture['hack_reference'](hack_assets, int(page))).hexdigest()
            expected_op = {'flat': 31, 'cache': 32, 'local': 34}[kind]
            for frame in stereo.values():
                assert frame['pixel_sha256'] == reference, phase
                assert [op for op, status, _ in frame['cache_commands'] if status == 1] == [expected_op], phase
                assert not [op for op, status, _ in frame['cache_commands'] if status != 1], phase
        for side in ('left', 'right'):
            assert len({pair[side]['link'] for pair in result.values()}) == 1
    for side in (() if hack_assets or hybrid_menu else ('left', 'right')):
        home = result['initial_frame'][side]
        for phase in ('first_home_wake','home_after_grid','second_home_wake'):
            state = result[phase][side]
            assert state['pixel_sha256']==home['pixel_sha256'] and state['link']==home['link']
    for pair in result.values():
        pair['stereo_write_to_last_ack_ms'] = max(eye['ack_unix_ms'] for eye in pair.values()) - min(
            eye['first_write_unix_ms'] for eye in pair.values())
        for side in ('left', 'right'):
            del pair[side]['ack_unix_ms'], pair[side]['first_write_unix_ms']
    if cached and not hack_assets:
        for side in ('left', 'right'):
            for phase in ('first_home_wake', 'grid_reopened', 'home_after_grid_reopen'):
                assert any(op == 32 and status == 1
                           for op, status, _ in result[phase][side]['cache_commands']), (phase, side)
            assert result['grid_reopened'][side]['pixel_sha256'] == result['grid'][side]['pixel_sha256']
            assert result['home_after_grid_reopen'][side]['pixel_sha256'] == result['initial_frame'][side]['pixel_sha256']
        assert any(op == 32 and status == 4
                   for op,status,_ in result['second_home_wake']['right']['cache_commands'])
        assert any(op == 32 and status == 1
                   for op,status,_ in result['second_home_wake']['left']['cache_commands'])
    return result


if __name__ == '__main__':
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--hack-assets', type=Path)
    parser.add_argument('--hybrid-menu', action='store_true')
    args = parser.parse_args()
    root = args.root
    if args.hybrid_menu and not args.hack_assets:
        parser.error('--hybrid-menu requires --hack-assets')
    with tempfile.TemporaryDirectory(prefix='openfclw-cache-audit-') as work:
        directory = Path(work)
        (directory/'display.c').write_text(fixture['DISPLAY'])
        if args.hack_assets:
            print(json.dumps(replay(root, directory, True, args.hack_assets, args.hybrid_menu), indent=2))
            sys.exit(0)
        control = replay(root/'control', directory, False)
        cached = replay(root/'cached', directory, True)
        for phase in ('initial_frame','first_home_wake','second_home_wake'):
            for side in ('left','right'):
                assert control[phase][side]['pixel_sha256'] == cached[phase][side]['pixel_sha256']
        print(json.dumps({'uncached': control, 'cached': cached}, indent=2))
