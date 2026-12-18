#!/usr/bin/env bash
set -eu

version=$1

# Release the devices and ports before the next test, including on failure.
cleanup() {
    local pid
    for pid in $(jobs -pr); do
        kill "$pid" 2>/dev/null || true
    done
    wait
}
trap cleanup EXIT

echo "Loopback"
./build/examples/csp_server_client -T 10 -v "$version"

echo "KISS client"
socat -d -d -d pty,raw,echo=0,link=build/pty1 pty,raw,echo=0,link=build/pty2 &
sleep 1
./build/examples/csp_server -k build/pty1 -a 1 -T 10 -v "$version" &
./build/examples/csp_client -k build/pty2 -a 2 -C 1 -t -v "$version"
cleanup

echo "KISS server"
socat -d -d -d pty,raw,echo=0,link=build/pty1 pty,raw,echo=0,link=build/pty2 &
sleep 1
./build/examples/csp_client -k build/pty2 -a 2 -C 1 -T 10 -v "$version" &
./build/examples/csp_server -k build/pty1 -a 1 -t -v "$version"
cleanup

echo "ZMQ client"
./build/examples/zmqproxy -v "$version" &
./build/examples/csp_server -z localhost -a 1 -T 10 -v "$version" &
./build/examples/csp_client -z localhost -a 2 -C 1 -t -v "$version"
cleanup

echo "ZMQ server"
./build/examples/zmqproxy -v "$version" &
./build/examples/csp_client -z localhost -a 2 -C 1 -T 10 -v "$version" &
./build/examples/csp_server -z localhost -a 1 -t -v "$version"
cleanup

echo "CAN server and client"
./build/examples/csp_server -c vcan0 -a 1 -T 10 -v "$version" &
server_pid=$!
result=0
./build/examples/csp_client -c vcan0 -a 2 -C 1 -T 10 -v "$version" || result=$?
wait "$server_pid" || result=$?
if [ "$result" -ne 0 ]; then
    exit "$result"
fi

echo "UDP server"
./build/examples/csp_server -u 127.0.0.1 -a 1 -T 10 -v "$version" &
./build/examples/csp_client -u 127.0.0.1 -a 2 -C 1 -T 10 -v "$version"
wait "$!"

echo "UDP client"
./build/examples/csp_client -u 127.0.0.1 -a 2 -C 1 -T 10 -v "$version" &
./build/examples/csp_server -u 127.0.0.1 -a 1 -T 10 -v "$version"
wait "$!"
