#!/bin/sh
# setup-ecg-io.sh - configure Raspberry Pi 4 pins and drivers for ecgmon (QNX 8)
#
#   usage:  setup-ecg-io.sh [mcp3008|ads1115]      (run as root)
#
# Pins used (BCM numbering):
#   board A (Lead I)   LO+ -> GPIO23 (pin 16)   LO- -> GPIO24 (pin 18)
#   board B (Lead II)  LO+ -> GPIO5  (pin 29)   LO- -> GPIO6  (pin 31)
#     inputs with pull-up, so an unplugged board reads "leads off"
#   SDN of both boards -> GPIO25 (pin 22), output high = AD8232 enabled
#     (optional; or tie SDN to 3.3 V)
#   MCP3008: SPI0 GPIO8-11 (ALT0)      ADS1115: I2C1 GPIO2/3 (ALT0)

ADC=${1:-mcp3008}
DIR=$(cd "$(dirname "$0")" && pwd)

have() { command -v "$1" >/dev/null 2>&1; }
wait_dev() {   # wait_dev path seconds
    if have waitfor; then waitfor "$1" "$2" >/dev/null 2>&1; else
        i=0; while [ ! -e "$1" ] && [ $i -lt "$2" ]; do sleep 1; i=$((i+1)); done
    fi
    [ -e "$1" ]
}

if ! have gpio-bcm2711; then
    echo "gpio-bcm2711 not found. It ships with the Raspberry Pi 4 BSP" >&2
    echo "(com.qnx.qnx800.bsp.hw.raspberrypi_bcm2711_rpi4); copy it to /usr/bin." >&2
    exit 1
fi

echo "lead-off inputs: GPIO23,24 (Lead I board), GPIO5,6 (Lead II board)"
gpio-bcm2711 set 23,24,5,6 ip pu
echo "AD8232 SDN: GPIO25 driven high"
gpio-bcm2711 set 25 op
gpio-bcm2711 set 25 dh

case "$ADC" in
mcp3008)
    echo "SPI0 pins: GPIO7-11 -> ALT0"
    gpio-bcm2711 set 7-11 a0
    if [ -e /dev/io-spi/spi0/dev0 ]; then
        echo "/dev/io-spi/spi0/dev0 already exists - make sure dev0 is configured for"
        echo "the MCP3008 (mode 0, <=1 MHz); see $DIR/spi-ecg.conf"
    else
        CONF="$DIR/spi-ecg.conf"
        [ -f "$CONF" ] || CONF="$DIR/../config/spi-ecg.conf"
        if have spi-bcm2711; then DRV=spi-bcm2711
        elif have spi-master; then DRV=spi-master
        else
            echo "No SPI driver (spi-bcm2711) found; copy it from the RPi4 BSP." >&2
            exit 1
        fi
        echo "starting $DRV -c $CONF"
        $DRV -c "$CONF" &
        wait_dev /dev/io-spi/spi0/dev0 5 || { echo "SPI device did not appear" >&2; exit 1; }
    fi
    echo "ready: ./ecgmon -a mcp3008"
    ;;
ads1115)
    echo "I2C1 pins: GPIO2,3 -> ALT0"
    gpio-bcm2711 set 2,3 a0
    if [ ! -e /dev/i2c1 ]; then
        if ! have i2c-bcm2711; then
            echo "i2c-bcm2711 not found; copy it from the RPi4 BSP." >&2
            exit 1
        fi
        echo "starting i2c-bcm2711 on BSC1 (0xfe804000) as /dev/i2c1, 400 kHz"
        i2c-bcm2711 -p0xfe804000 --b400000 --u1 &
        wait_dev /dev/i2c1 5 || { echo "/dev/i2c1 did not appear" >&2; exit 1; }
    fi
    echo "ready: ./ecgmon -a ads1115"
    ;;
*)
    echo "usage: $0 [mcp3008|ads1115]" >&2
    exit 2
    ;;
esac
