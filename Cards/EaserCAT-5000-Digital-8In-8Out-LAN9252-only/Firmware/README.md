# EaserCAT 5000 - EEPROM contents

The card has no MCU, so there is no firmware to build. The LAN9252 only needs
an EEPROM with valid contents. Make the binary file from the ESI file:

```
python3 gen_e5000_sii.py Dig_8IN_8OUT.xml eeprom.bin
```

Write it with the EtherCAT master, where `<n>` is the card's position on the bus
(see `ethercat slaves`), then power cycle the card:

```
ethercat sii_write -p <n> eeprom.bin
```

`ethercat-conf.xml` is an example configuration for linuxcnc-ethercat. Set `idx`
to the card's position.
