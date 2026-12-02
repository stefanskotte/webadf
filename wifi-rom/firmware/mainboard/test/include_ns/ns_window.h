#pragma once
void ns_window(void);
void ns_torn(int where);   // inside a seqlock's window: 1 a want's writer between its fields, 2 a want's reader between
