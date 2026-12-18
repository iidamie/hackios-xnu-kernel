#!/usr/bin/env python3
"""Run AdrenoMetal's monitor reproducer and exercise dada's slot and finish paths.

Run on Linux with clang++, GNU libobjc and the pinned AdrenoMetal git object.
The argument is the actual NativeBridgeMetalFrontend.mm used in the build.
"""
import argparse
import ast
from pathlib import Path
import subprocess
import sys
import tempfile


REVISION = '545f65bf3395ad80407faffc13aec7bf98e458d9'
REFERENCE = Path(__file__).resolve().parents[4] / 'references/UniXNU-AdrenoMetal'


def section(source, begin, end):
    start = source.index(begin)
    return source[start:source.index(end, start + len(begin))]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    args = parser.parse_args()
    source = args.source.read_text()
    script = subprocess.check_output(['git', '-C', str(REFERENCE), 'show',
                                      REVISION + ':tools/test-command-buffer-monitor.py'], text=True)
    subprocess.run([sys.executable, '-', '--source', str(args.source)], input=script, text=True, check=True)
    # Reuse the exact same GNU Objective-C array and dispatch group peers.
    peer = next(ast.literal_eval(stmt.value) for stmt in ast.parse(script).body
                if isinstance(stmt, ast.Assign) and getattr(stmt.targets[0], 'id', '') == 'peer')
    prefix = peer[:peer.index('struct CommitRecord')]
    command = section(source, '@implementation NBCommandBuffer', '@implementation NBQueue')
    if '@synchronized(self)' in command:
        raise AssertionError('public monitor reintroduced in NBCommandBuffer')
    slot = section(command, '- (void)giveSlot {', '- (id<MTLCommandQueue>)commandQueue')
    finish = section(command, ' NSArray *scheduledHandlers=nil;', ' dispatch_queue_t queue=_queue.completionQueue;')
    test = prefix + r'''
constexpr bool NO=false;
static unsigned gHandlersDone;
struct Queue { unsigned slots; };
static void dispatch_semaphore_signal(unsigned &slots) { ++slots; }
__attribute__((objc_root_class))
@interface NBCommandBuffer <MTLCommandBuffer> {
    Class isa;
@public
    std::mutex _callbackLock;
    std::atomic<bool> _schedulingDelivered;
    bool _completionDelivered, _holdsSlot;
    Queue _queue;
    NSArray *_scheduledHandlers, *_completedHandlers;
    Group *_schedulingHandlers, *_handlers;
}
- (void)finish;
- (void)giveSlot;
+ (id)new;
@end
@implementation NBCommandBuffer
+ (id)new {return class_createInstance(self,0);}
SLOT_METHOD
- (void)finish {
 [self giveSlot];
 FINISH_CALLBACKS
 run();
}
@end
int main() {
    for(bool scheduled : {false,true}) {
        NBCommandBuffer *cb=[NBCommandBuffer new];
        new (&cb->_callbackLock) std::mutex;
        new (&cb->_schedulingDelivered) std::atomic<bool>(scheduled);
        cb->_holdsSlot=true;
        cb->_scheduledHandlers=[NSArray new];cb->_completedHandlers=[NSArray new];
        Group s,c;cb->_schedulingHandlers=&s;cb->_handlers=&c;
        unsigned order=0;auto record=&order;
        MTLCommandBufferHandler first=^(id<MTLCommandBuffer> buffer){
            std::lock_guard<std::mutex> guard(((NBCommandBuffer *)buffer)->_callbackLock);
            *record=*record*10+1;
        };
        MTLCommandBufferHandler second=^(id<MTLCommandBuffer> buffer){
            std::lock_guard<std::mutex> guard(((NBCommandBuffer *)buffer)->_callbackLock);
            *record=*record*10+2;
        };
        if(!scheduled)cb->_scheduledHandlers->item=(id)first;
        cb->_completedHandlers->item=(id)second;
        std::thread worker;
        bool returned=false;
        @synchronized(cb) {
            worker=std::thread([cb]{[cb finish];[cb giveSlot];});
            std::unique_lock<std::mutex> lock(c.lock);
            returned=c.changed.wait_for(lock,std::chrono::milliseconds(400),[&]{return c.leaves==1;});
        }
        worker.join();
        if(!returned || c.leaves!=1 || s.leaves!=unsigned(!scheduled) || order!=(scheduled?2u:12u) ||
           !cb->_completionDelivered || !cb->_schedulingDelivered || cb->_queue.slots!=1)return 1;
    }
    puts("PASS: slot returned once, failed and scheduled buffers finish in order under caller monitor");
}
'''
    with tempfile.TemporaryDirectory(prefix='ace6-callbacks-') as tmp:
        path = Path(tmp) / 'callbacks.mm'
        path.write_text(test.replace('SLOT_METHOD', slot).replace('FINISH_CALLBACKS', finish))
        binary = path.with_suffix('')
        subprocess.run(['clang++', '-std=c++17', '-fblocks', '-fobjc-runtime=gcc', '-pthread',
                        '-Wall', '-Wextra', '-Werror', str(path), '-lobjc', '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True, timeout=5)


if __name__ == '__main__':
    main()
