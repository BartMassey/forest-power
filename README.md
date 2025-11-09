# Forest Power
Bart Massey 2025

This simple circuit is intended to provide solar power for
reliable indefinite-term operation under low-light evergreen
forest conditions. The circuit and design are based on a
conversation with Claude Sonnet 4.5.

Energy calculations suggest that there is a very large
safety margin (4-8×) for operation of the power system plus
some reasonable low-energy application components in a
typical Pacific Northwest old-growth forest.  The system can
operate on battery for many months when solar power is
unavailable.

The system consists of MPPT buck conversion for an array of
four solar cells, backed by 3 NiMH low-discharge D-cell
batteries. Operation is controlled by an ultra-low-power
microcontroller performing active MPPT in firmware.  Most of
this processor should still be available for running the
application.

Specifically:

* The batteries are cheap. (~$US5 per cell)

* The recommended microcontroller is the STM32L072CZT6, an
  LQFP48 part which has enough pins and peripherals for the
  power setup plus plenty extra to be accomodate most
  applications. (~US$2)

* The recommended solar cell is any stock 156mm
  monocrystalline solar panel. (~US$20 per cell)

* There is a schematic, LCSC BOM, and C software sketch here
  that should provide a good starting point for building
  this out.

* Low-discharge NiMH was chosen over LiFePo because of its
  better forest safety and better safe operating temperature
  range with similar pricing.

## License

This work is made available under the "MIT License". See the
file `LICENSE.txt` in this distribution for license terms.
