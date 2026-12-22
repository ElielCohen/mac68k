/* SIZE: can run in background, 32-bit clean; 800K preferred, 520K minimum */
data 'SIZE' (-1) {
    $"5880 000C 8000 0008 2000"
};
/* Gateway address (the computer running the gateway). Edit with ResEdit if it changes. */
data 'STR ' (128, "Gateway address") {
    $"0A" "10.0.0.110"
};
