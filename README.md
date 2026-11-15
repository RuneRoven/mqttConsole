# MQTT Console Client

This is a small console-based MQTT client written in C++ using the Eclipse Paho library and ncurses for the UI. The ui and usage is inspired on the great and widely used [MQTT Explorer](https://mqtt-explorer.com/) by Thomas Nordquist. The aim is simplicity and perfomance, so no external dependencies/libraries unless absolutely necessary and i have tried to make all parts as performant as possible. I wanted to keep the binary as small as possible and my initial use case was to have a small console based mqtt browser to test mqtt broker connectivity from inside a docker container.

# Usage
change the the file to executable and run using:
```bash
chmod +x mqtt_console
./mqtt_console
```

use the client_config.json to add default settings if you like. Else change the settings in the program.
Settings can only be changed when disconnected, except log limit.
Use TAB to switch between the windows.
If the right window with values is selected you can press SPACE to pause the UI if you want the values to be still.
Ctrl+Q exits the program.

## TODO
* publish function
* help section

## Dependencies
- Eclipse Paho C++ MQTT Library
- ncurses

# Fetching the binary and run
## Alpine (busybox wget) or anything with wget
```bash 
wget -qO mqtt_console https://github.com/OWNER/REPO/releases/latest/download/mqtt_console-static-x86_64 && chmod +x mqtt_console
```
## with curl
```bash
curl -fsSL -o mqtt_console https://github.com/OWNER/REPO/releases/latest/download/mqtt_console-static-x86_64 && chmod +x mqtt_console
```
## Testing
```bash
rm -rf /tmp/mqttConsole_build
bash build.sh /tmp/mqttConsole_build
ctest --test-dir /tmp/mqttConsole_build --output-on-failure
```
## Local test for alpine
```bash
chmod +x mqtt_console-static-x86_64
docker run --rm -it -v "$PWD/mqtt_console-static-x86_64":/m alpine:3.20 /m
```
## Debug
```bash
bash build.sh /tmp/mqttConsole_build_debug -DCMAKE_BUILD_TYPE=Debug
```

## Installation
To install the MQTT Console Client, run the following commands:
```bash
./build.sh                          # builds into ./build (default)
./build.sh /my/path                 # builds into /my/path instead
./build.sh /my/path -DSTATIC_LINKING=ON   # custom build dir + extra cmake flags
sudo ./install.sh                   # installs from whichever dir was last built
```

## build with dynamic linking
cmake -S ./ -B /buildDir/mqttConsole_build -DCMAKE_BUILD_TYPE=Debug
cmake --build . -j $(nproc)

## Build with static linking
```bash
rm -rf /buildDir/mqttConsole_build_static
cmake -S /path/to/your/project -B /buildDir/mqttConsole_build_static -DCMAKE_BUILD_TYPE=Release -DSTATIC_LINKING=ON
cmake --build /buildDir/mqttConsole_build_static -j $(nproc)
ldd /buildDir/mqttConsole_build_static/mqtt_console
```
#### On Debian/Ubuntu:
```bash
sudo apt update
sudo apt install build-essential cmake git libncurses5-dev libncursesw5-dev
```

### Run the Client
```bash
./mqtt_console
```
