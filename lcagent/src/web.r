/* SIZE: can run in background, 32-bit clean; 1216K preferred, 960K minimum */
data 'SIZE' (-1) {
    $"5880 0013 0000 000F 0000"
};
/* Gateway address (the computer running the gateway). Edit with ResEdit if it changes. */
data 'STR ' (128, "Gateway address") {
    $"0A" "10.0.0.110"
};
