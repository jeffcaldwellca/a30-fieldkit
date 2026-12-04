#!/bin/sh
cd "$(dirname "$0")/../FieldKit"
./fieldkit --app-dir "$(pwd)" --probe
