# 1. Replace the entire doctoc block with Doxygen's [TOC] marker
sed -i '/<!-- START doctoc generated TOC please keep comment here to allow auto update -->/,/<!-- END doctoc generated TOC please keep comment here to allow auto update -->/c\[TOC]' README.md

# 2. Two-pass Doxygen build
rm -rf ./docs/html public
doxygen ./docs/Doxyfile
doxygen ./docs/Doxyfile
cp -arf ./docs/html public

# 3. Restore doctoc markers at the exact [TOC] location, then regenerate TOC
sed -i 's/^\[TOC\]$/<!-- START doctoc generated TOC please keep comment here to allow auto update -->\n<!-- END doctoc generated TOC please keep comment here to allow auto update -->/' README.md
doctoc README.md
