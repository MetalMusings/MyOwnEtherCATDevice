# MetalMusings EtherCAT device

This repository contains the EtherCAT devices I have designed, built and put in use in linuxcnc.

Everything should be here: 
- Schematics, PCB layouts, and what is needed to build the boards.
- Software tools to create an ESI-file and program the ESC eeprom. 
- Software tools to create the application running on an STM32F407VG.
- A big learning curve is hidden in here as well

I have (so far) used two different ESC ICs: LAN9252 and Ax58100. 
Both work, I can't really see a difference. 
The Ax58100 has a leg spacing of 0.4 mm, 0.5 mm for the LAN9252, if that matters.
On paper the Ax58100 has more built-in functionality like stepper motor drivers,
but the documentation is lacking. Or my understanding of the documentation is lacking.
The Ax58100 supposedly has more efficient access to registers and data.
The indirection scheme is the main objection to using LAN9252, I have read.
The LAN9252 is the tried and tested IC of the two. If you don't know, go for the LAN9252.

The EtherCAT cards, which I call EaserCAT cards, use an EtherCAT chip and a normal MCU.
I have used the STM32F407VGT6. The EtherCAT chip does the network talk and other 
EtherCAT things. The STM32 does the application things, like reading and setting pins high or low,
reading encoder inputs, generating stepper motor pulses and other interesting applications one can think of.
There is a narrow interface between the two: SPI and a couple of lines for synchronization.
Any decent MCU can do that, it doesn't have to be an STM32F407VGT6. I have tested with an ESP32 with success.
Feel free to experiment with other processors.

I learned most of what I know about EtherCAT through a number of YouTube videos I made.
There are accompanying git branches. For example, for video 8 you can check out the
Video8 branch to get the software tree in the state at the video.
More info on the videos, which are now more of historical interest, but also a bit of learning by following [this link](Videos.md)

December 2026 updates come after a review by Claude. Some issues were fixed in the firmware,
you are advised to update. The E3000 has been upgraded to CiA 402 profile. A new hardware
version is made with improved output current capabilities and a true 0-10V vfd interface.
Several of the other cards have a hardware update to allow writing of EEPROM directly
from the MCU. No more TwinCAT needed.

And of course, this work builds on the work of many others. This would not be possible without their work. 
I'm just reusing what they did and maybe expanding on it.

Here is the start of [building instructions](Build.md)

## EaserCAT 2000 - a testbench for ESC+MCU, SOES, stepper generator, linuxcnc

![Picture of EaserCAT 2000 board](Utils/Pictures/EaserCAT-2000.png)

This was the first card that got used in Linuxcnc. Follow [link here](Cards/EaserCAT-2000/)
I think I got it working pretty well in the end. There was, and still is, an issue with
synchronization between the linuxcnc servo-loop and the ESC DC loop.
I don't remember the status of it anymore, it was some time ago I worked with it.
The main thing was that it lacked optocouplers and isolation for the external signals.

Go with the E3001 if you consider this.

## EaserCAT 3001 - All in one CiA 402 board with Ax58100

![Picture of EaserCAT 3001 board](Utils/Pictures/EaserCAT-3001.png)

This card is an evolution of the EaserCAT 3000. It is now a CiA 402 profile drive.
It features four stepper driver outputs, input for a THCAD arc voltage card, an incremental encoder counter, 
a 0-10V vfd interface; plus some 4 I/O for any possible extension. The IOs are isolated from the MCU.

The firmware now makes it a four-axis CiA402 stepper drive (ETG.6010, csp and csv, product code
0x3001): see [CiA402.md](Cards/EaserCAT-3001-Digital-Stepper-Analog-Encoder-Frequency/Firmware/CiA402.md).
A LinuxCNC configuration for linuxcnc-ethercat and the IgH kernel master is in
[linuxcnc/configs/axis-cia402](Cards/EaserCAT-3001-Digital-Stepper-Analog-Encoder-Frequency/linuxcnc/configs/axis-cia402/).

[Link here](Cards/EaserCAT-3001-Digital-Stepper-Analog-Encoder-Frequency/)

## EaserCAT 3000 - All in one board with Ax58100

![Picture of EaserCAT 3000 board](Utils/Pictures/EaserCAT-3000.png)

Use the 3001 if you consider this.

This card is an evolution of the EaserCAT 2000 and was intended to be used in my plasma cutter.
It features four stepper driver outputs, input for a THCAD arc voltage card, an encoder, 
an analog output (0-3.3 V from the MCU's DAC; a spindle's 0-10 V or +-10 V input needs an external amplifier), eight digital inputs, four digital outputs, 
plus some 12 I/O for any possible extension. The IOs are isolated from the MCU.

However, I couldn't get this card to work, almost at all. The Ax58100 didn't even load the eeprom. 
Struggling with the documentation for the Ax58100, which formed my negative opinion about that,
I gave up and let it sit for over half a year. It was first when someone came and asked 
questions around it I had another look. I built a new board, and it all started to work.
At time of writing it all seems to work.

The firmware now makes it a four-axis CiA402 stepper drive (ETG.6010, csp and csv, product code
0x3402): see [CiA402.md](Cards/EaserCAT-3000-Digital-Stepper-Analog-Encoder-Frequency/Firmware/CiA402.md).
A LinuxCNC configuration for linuxcnc-ethercat and the IgH kernel master is in
[linuxcnc/configs/axis-cia402](Cards/EaserCAT-3000-Digital-Stepper-Analog-Encoder-Frequency/linuxcnc/configs/axis-cia402/).

[Link here](Cards/EaserCAT-3000-Digital-Stepper-Analog-Encoder-Frequency/)

## EaserCAT 4000 - THCAD reader

![Picture of EaserCAT 4000 board](Utils/Pictures/EaserCAT-4000.png)

I made this board whose single purpose is to read the PWM frequency from Mesa's THCAD board.

The THCAD board reads the voltage between the plasma torch and the workpiece, around 100V. 
Highly isolated, and with a voltage to frequency converter it delivers a differential pwm signal. 
The frequency of this signal can be related to the voltage.
That's what's needed for linuxcnc torch height control.

The board works, but is relegated to history, replaced by the EaserCAT-6000.

[Link here](Cards/EaserCAT-4000-THCAD-Reader/)

## EaserCAT 5000 - Digital IO without MCU

![Picture of EaserCAT 5000 board](Utils/Pictures/EaserCAT-5000.png)

A card just doing Digital Input and Digital Output. The intentions were to read 
limit switches and some other switches around the plasma torch. And to switch on the plasma torch.
It's a single LAN9252, configured for local IO. Optocouplers are attached to IO pins for isolation.
It has been tested on the bench, it works with TwinCAT.

I recently learned how to interface it to LinuxCNC.
Tested to work in LinuxCNC. However, the board has a very basic design and would
need a re-design of the I/O circuitry before real use. That can relatively easily
be done. If you consider that path, check out the Ax58100 that is on a different
level regarding user functions. You can make a high-performance stepper generator
without any MCU. Just saying.

This board is now relegated to history, replaced by the EaserCAT-6000.

[Link here](Cards/EaserCAT-5000-Digital-8In-8Out-LAN9252-only/)

## EaserCAT 6000 - Digital IO and frequency input

![Picture of EaserCAT 6000 board](Utils/Pictures/EaserCAT-6000.png)

Finally, a card that was actually used in a real system. This card was used in my plasma cutter. 
It has 12 digital inputs, 4 digital outputs and a frequency counter to get
the input from Mesa's THCAD (reader of voltage between plasma nozzle and workpiece).\
All digital IOs are opto-isolated and the frequency input uses an RS-485 receiver.

In the plasma cutter, it did the job. There are three ECT60 stepper motor drivers.
And the EaserCAT-6000 card. It handled limit switches for X, Y and Z, floating switch,
break-away switch, and plasma Arc OK signal. There is room for e-stop and other switches.\
The plasma torch is switched on using one of the digital outputs.\
THCAD is an older model with full voltage input. Frequency divider is set to 1/32.

This board replaced EaserCAT-4000 and EaserCAT-5000. 
But see the E7000.

![Inside the cabinet](Utils/Pictures/EaserCAT-6000-in-cabinet.png)

[Link here](Cards/EaserCAT-6000-THCAD-reader+Digital-IO/)

A few weeks later and I've used this card in the plasma cutter for quite a bit of cutting and it hasn't missed a beat. Works so well. THC follows the sheet surface up and down. Awesome.

## EaserCAT Torch Height Control - EaserCAT 7000 with THTIC and THTIC2

Actually something useful again - not one, but two, plasma torch voltage readers.
They replace the THCAD board and come with the entire chain from voltage reading to the introduction of a calibrated voltage to linuxcnc for use in QtPlasmaC. 

Let's start with the plasma cutter. There is either a THTIC or THTIC2 mini-board, which reads the plasma torch voltage, and through a voltage divider lowers it to about 2 Volts during cutting. This voltage is converted by an analog to digital converter and feeds the digitized voltage to the EaserCAT 7000 board via an I2C bus (cable). The EaserCAT 7000 board makes the voltage available both as the raw read voltage for further scaling, or as a calibrated voltage using entered calibration constants.

The plasma torch voltage is DCEN - DC Electrode Negative. The workpiece ground is often connected to ground/earth.
With ground as the reference voltage, the plasma torch voltage ranges between 0 V and -200 V.
An inverting operational amplifier switches the polarity for the ADC. The ground planes on the circuit board are connected to the workpiece ground.

An important feature of THTIC and THTIC2 is that the plasma voltage side is isolated from the linuxcnc signal side. The isolation level is better than 1.5 kV. This is achieved by an I2C isolator and an isolated DC-DC converter. The difference between the two cards is the choice of ADC. THTIC uses MCP3221 and THTIC2 uses ADS1014. Both are 12-bit analog to digital converters, ADS1014 is perhaps an 11-bit, both with sampling rates around 3 kHz. A newly measured voltage value can be obtained every 1 ms. Of course you only choose one of the two. Since it seemed pretty easy when I did it, I made two different ones. Always good to have options.

The boards are relatively small, 42x30 mm. Voltage 5V in, current less than 10 mA. I2C Data and clock. 

### THTIC
![THTIC](Utils/Pictures/THTIC-front.png) 
![THTIC](Utils/Pictures/THTIC-back.png)

### THTIC2
![THTIC2](Utils/Pictures/THTIC2-front.png) 
![THTIC2](Utils/Pictures/THTIC2-back.png)

### EaserCAT-7000 Digital IO and I2C voltage reader
![THTIC2](Utils/Pictures/EaserCAT-7000.png)

EaserCAT-7000 is an EaserCAT-6000 board where the THCAD frequency input has been replaced by the I2C bus.
There are twelve digital inputs and four digital outputs.

Currently the EaserCAT-7000 can handle two I2C voltage readers, on different I2C addresses.\
Configuration of the connected I2C devices is done by setting the voltage reader type in SDOs 0x2000:1 and 0x2001:1 for device 1 and 2. The I2C device type is set to 0 by default. A zero means no I2C ADC. Entering a 1 in 0x2000:1 selects the MCP3221, and a 2 in 0x2000:1 selects the ADS1014.\
The I2C address for the ADC is written into SDOs 0x2000:2 and 0x2001:2. The address for the MCP3221 is selected when it is purchased - there are 8 different models each with a different I2C address 0x48-0x4f. The THTIC2 board has the address fixed at 0x48; can be modified during pcb assembly to 0x49 quite easily - check datasheet. Short version is to cut Addr-Gnd and add Addr-Vcc.

Pay attention to the polarity when connecting the plasma voltage leads to the THTIC and THTIC2. Varc+ must have higher voltage potential than Varc- (as one would expect). The voltage divider may need to be adjusted, there is now one 100 kOhm resistor and a 2.2 kOhm resistor, which brings down 100 V to around 2 V. Adjust as needed. For high voltage, pay attention to the max allowed voltage of the resistor. The ADC likes to have around 2-3 Volts when cutting.

The experience with these cards has been very good. I used the THTIC a lot, cutting for at least an hour of cutting time, with THC enabled and active. A status variable shows that it has been working the whole time, no stops or resets. After that I switched to the THTIC2 card and have been using that since. Works really well.

## THCLIP Enable ohmic sensing with the IPTM-60/80 torch

This is for the torches known as IPT-60 PT-60 S45 IPTM-60 IPTM-80 and many more that have blowback start with the torch tip exposed and normally shorted to the torch electrode. Normally this torch can't use ohmic sensing since all parts are connected to ground. At least on my machine, a Herocut 8000, the blowback start cable from the torch can be cut during sensing. This enables ohmic sensing and it continues to operate in other situations.

![THCLIP](Utils/Pictures/THCLIP1.png)

![THCLIP](Utils/Pictures/THCLIP2.png)

I tried at first to use the normal Arc voltage reader to detect any contact between the torch and the work piece during probing. However, that was not reliable - it seems there is electronics involved with the arc voltage. Don't want to know details. 

I put a second voltage reader THTIC2 close to the THCLIP and measure the 24V applied after the relay. Monitoring this voltage turns out to be reliable and makes the ohmic sensing work really well.

I have made an adaptation to the EaserCAT 7000 to handle the contact. The relay has a short, some 10 msecs, setup time. The read voltage must therefore first go above the voltage limit before it starts to scan for the voltage to go below the voltage limit which indicates contact.

The Trafimet torch hose connectors are called FY0022 and FY0023. The relay is a 24V 40A standard car relay. Check out the Kicad schematics for the other parts.

![Schema](Utils/Pictures/THCLIP3.png)
Leads 1 and 4 are the blowback arc start ground leads in my torch. They get cut by the relay during ohmic sensing. Voltage is measured on connector J3, between pin 1 and pin 2.

![Ready for use](Utils/Pictures/THCLIP4.png)

## License

Don't violate the original licenses. No warranties. Use it any way you like.\
Remember: It is a hobby project, not a product.
