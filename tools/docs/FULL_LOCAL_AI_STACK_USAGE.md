# Full Local AI Stack Usage

Script:

`D:\esp-code\BLE-WIFI\tools\launchers\quick\start_local_ai_stack.bat`

Stop script:

`D:\esp-code\BLE-WIFI\tools\launchers\quick\stop_local_ai_stack.bat`

## Purpose

This script starts the full local development path for:

1. local MQTT broker
2. cloud consumer
3. cloud API
4. real model bridge

It is meant to reduce repeated manual menu operations.

## What it checks

Before startup it checks:

1. whether port `1883` is occupied
2. whether port `8083` is occupied
3. whether `mosquitto` may be blocking the BLE-WIFI local broker

## What it starts

1. `BLE-WIFI Local MQTT Broker`
2. `BLE-WIFI Cloud Consumer`
3. `BLE-WIFI Cloud API`

## Important note

The cloud consumer in this script connects to:

`127.0.0.1:1883`

The ESP32 receiver should connect to your PC LAN IP:

`192.168.249.254:1883`

This only works if your local broker is actually listening on `0.0.0.0:1883`
and Windows firewall allows inbound access.

## Recommended use order

1. run this script
2. confirm broker window prints `0.0.0.0:1883`
3. confirm broker window prints `0.0.0.0:8083`
4. confirm consumer window prints MQTT connected
5. open dashboard

## How to stop

Run:

`D:\esp-code\BLE-WIFI\tools\launchers\quick\stop_local_ai_stack.bat`

## If startup still fails

Check these first:

1. another `mosquitto` instance is occupying `1883`
2. Windows firewall still blocks inbound `1883/8083`
3. the ESP32 receiver is not pointing to your PC LAN IP

