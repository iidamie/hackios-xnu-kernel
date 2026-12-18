#!/usr/bin/env python3
"""Use the pinned A830 level generator with portable dtc string-list input.

Linux dtc may print a compatible list as one quoted string containing \0,
where the upstream macOS capture used comma-separated strings. Decode both
representations identically; preserve the upstream generator and DTB pin.
"""
from pathlib import Path
import argparse,importlib.util,sys

def load_generator(path):
 spec=importlib.util.spec_from_file_location('ace6_a830_levels',path)
 module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
 original=module.Node.strings
 def strings(node,name):
  return [part for value in original(node,name) for part in value.split('\0')]
 module.Node.strings=strings
 return module

def main():
 parser=argparse.ArgumentParser(add_help=False);parser.add_argument('--generator',type=Path,required=True)
 args,rest=parser.parse_known_args();module=load_generator(args.generator)
 if '--self-test' in rest:
  a=module.parse('/dts-v1/; / { compatible = "first\\0second"; };')
  b=module.parse('/dts-v1/; / { compatible = "first", "second"; };')
  assert a.strings('compatible')==b.strings('compatible')==['first','second']
  assert module.parse('/dts-v1/; / { compatible = ""; };').strings('compatible')==['']
 sys.argv=[str(args.generator),*rest]
 return module.main()

if __name__=='__main__':sys.exit(main())
