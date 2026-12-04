#!/bin/sh
cd "$(dirname "$0")"
mkdir -p logs/sessions state home
export FK_HOME="$(pwd)"
./fieldkit --app-dir "$FK_HOME" 2>>logs/fieldkit-stderr.log
