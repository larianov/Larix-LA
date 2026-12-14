Sends: 0x27(magic number) -> expects 0x72(number magic)
Sends: 0xC5(start config)
Sends: 0x4D(M10K)/0x44(ddr3)/0x53(stream) -> expects: 0x01(ack)
Sends: 0x54(trigger)
Sends 3 bytes: 0x43(command) and 0x00 and 0x00  / 0x45(edge) and 0x52(rising)/0x4C(falling) and channel as hex -> expects 0x01
Sends 5 bytes: 0x46(frequency) and 4 bytes as frequency -> expects 0x01
Sends 5 bytes: 0x4E(samples) and 4 bytes as samples(for stream everything should filled with zero) -> expects 0x01
Sends 2 bytes: 0x41(starting channel) and 1 byte as starting channel -> expects 0x01
Sends 0x5c(end config) -> expects 0x01
Sends 0xFF -> expects 0x01
Fpga sends: 0x57(waits for edge)/0x75(running, once after start of sampling)
Sends 0x84 -> 0x01 data is ready, 0x02 data isn't ready
Sends 0x48 to take out data
After finishing of sampling fpga sends 5 bytes: 0x67, and 4 length bytes, DATA, crc check, if host is accepted, host sends 0x10
0x77 to stop fpga and start over from magic number



if sampling is endless, host have 2 more commands, 0x55 as stop sampling 0xFF start again, 
