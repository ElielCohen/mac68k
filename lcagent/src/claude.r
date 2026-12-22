/* SIZE: can run in background, 32-bit clean; 560K preferred, 400K minimum */
data 'SIZE' (-1) {
    $"5880 0008 C000 0006 4000"
};
/* Relay address (the computer running the relay). Edit with ResEdit if it changes. */
data 'STR ' (128, "Relay address") {
    $"0A" "10.0.0.110"
};
