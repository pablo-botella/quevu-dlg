//go:build cgo && !quevu_nogui

/* See cocoatest.go. */
#import <Cocoa/Cocoa.h>
#include <stdlib.h>
#include <string.h>

#include "cocoatest.h"

/* The page of the form in front: the only view of that class in sight. */
static NSView *page_in(NSView *v)
{
    if ([NSStringFromClass([v class]) isEqualToString:@"DLGPage"])
        return v;
    for (NSView *k in [v subviews]) {
        NSView *p = page_in(k);
        if (p)
            return p;
    }
    return nil;
}

static NSWindow *main_window(void)
{
    for (NSWindow *w in [NSApp windows])
        if (![w isKindOfClass:[NSPanel class]] && ([w isVisible] || [w isMiniaturized]))
            return w;
    return nil;
}

/* A label is a text field too, but nobody can write in it. */
static int is_label(NSView *v)
{
    return [v isKindOfClass:[NSTextField class]] && ![(NSTextField *)v isEditable];
}

static NSArray *controls(NSView *page)
{
    NSMutableArray *all = [NSMutableArray array];
    for (NSView *v in [page subviews]) {
        if ([v isKindOfClass:[NSScrollView class]])
            v = [(NSScrollView *)v documentView];
        if (!is_label(v))
            [all addObject:v];
    }
    /* In the order they are seen: by rows, and then across. */
    return [all sortedArrayUsingComparator:^NSComparisonResult(NSView *a, NSView *b) {
        NSPoint p = [a convertPoint:[a bounds].origin toView:page], q = [b convertPoint:[b bounds].origin toView:page];
        CGFloat pa = [a isFlipped] ? p.y : p.y - [a bounds].size.height;
        CGFloat qb = [b isFlipped] ? q.y : q.y - [b bounds].size.height;
        if (pa > qb + 8 || pa < qb - 8)
            return pa < qb ? NSOrderedAscending : NSOrderedDescending;
        return p.x < q.x ? NSOrderedAscending : NSOrderedDescending;
    }];
}

static void press(NSWindow *w, unichar c, NSUInteger flags)
{
    NSString *s = [NSString stringWithCharacters:&c length:1];
    NSEvent  *ev = [NSEvent keyEventWithType:NSEventTypeKeyDown
                                   location:NSZeroPoint
                              modifierFlags:flags
                                  timestamp:[[NSProcessInfo processInfo] systemUptime]
                               windowNumber:[w windowNumber]
                                    context:nil
                                 characters:s
                charactersIgnoringModifiers:s
                                  isARepeat:NO
                                    keyCode:0];
    [NSApp postEvent:ev atStart:NO];
}

static void run(ct_job *j)
{
    NSWindow *w = main_window();
    NSView   *page = w ? page_in([w contentView]) : nil, *v = nil;
    NSArray  *all = page ? controls(page) : [NSArray array];
    NSString *text = [NSString stringWithUTF8String:j->text], *out = nil;
    id        modal = [NSApp modalWindow];

    if (j->i >= 0 && (NSUInteger)j->i < [all count])
        v = [all objectAtIndex:j->i];
    switch (j->op) {
    case CT_CONTROLS:
        j->n = (int)[all count];
        break;
    case CT_FOCUSED: {
        id r = [w firstResponder];
        if ([r isKindOfClass:[NSTextView class]] && [(NSTextView *)r isFieldEditor])
            r = [(NSTextView *)r delegate];
        j->n = r && [all containsObject:r] ? (int)[all indexOfObject:r] : -1;
        break;
    }
    case CT_TEXT:
        if ([v isKindOfClass:[NSTextView class]])
            out = [(NSTextView *)v string];
        else if ([v isKindOfClass:[NSPopUpButton class]])
            out = [(NSPopUpButton *)v titleOfSelectedItem];
        else if ([v isKindOfClass:[NSTextField class]])
            out = [(NSTextField *)v stringValue];
        else if ([v isKindOfClass:[NSButton class]])
            out = [(NSButton *)v title];
        break;
    case CT_SET_TEXT:
        if ([v isKindOfClass:[NSTextView class]])
            [(NSTextView *)v setString:text];
        else if ([v isKindOfClass:[NSPopUpButton class]])
            [(NSPopUpButton *)v selectItemWithTitle:text];
        else
            [(NSTextField *)v setStringValue:text];
        break;
    case CT_CLICK:
        /* Not performClick: it waits a moment in a loop of its own, and a
         * picker that opens there would keep the test waiting. */
        if ([(NSControl *)v isEnabled]) {
            if ([[(NSButton *)v cell] showsStateBy])
                [(NSButton *)v setNextState];
            [NSApp sendAction:[(NSControl *)v action] to:[(NSControl *)v target] from:v];
        }
        break;
    case CT_KEY:
        press(w, (unichar)j->i, j->i == NSBackTabCharacter ? NSEventModifierFlagShift : 0);
        break;
    case CT_COMMAND:
        press(w, (unichar)j->i, NSEventModifierFlagCommand);
        break;
    case CT_MESSAGE:
        for (NSView *k in [page subviews])
            if (is_label(k) && ![k isHidden] && [[(NSTextField *)k textColor] isEqual:[NSColor systemRedColor]])
                out = [(NSTextField *)k stringValue];
        break;
    case CT_HEIGHT:
    case CT_WIDTH: {
        NSView *box = [v isKindOfClass:[NSTextView class]] ? (NSView *)[v enclosingScrollView] : v;
        j->n = (int)(j->op == CT_HEIGHT ? [box frame].size.height : [box frame].size.width);
        break;
    }
    case CT_IN_SIGHT: {
        NSView *box = [v isKindOfClass:[NSTextView class]] ? (NSView *)[v enclosingScrollView] : v;
        j->n = NSContainsRect(NSInsetRect([page visibleRect], -1, -1), [box frame]);
        break;
    }
    case CT_RESIZE:
        [w setContentSize:NSMakeSize(j->i >> 16, j->i & 0xffff)];
        break;
    case CT_PICKER:
        j->n = [modal isKindOfClass:[NSSavePanel class]] && [[(NSSavePanel *)modal title] isEqualToString:text];
        break;
    case CT_CANCEL:
        if ([modal isKindOfClass:[NSSavePanel class]])
            [(NSSavePanel *)modal cancel:nil];
        break;
    default:
        break;
    }
    if (out)
        j->out = strdup([out UTF8String]);
}

void ct_run(ct_job *job)
{
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    /* In every mode: the loop may be the one of a picker. */
    CFRunLoopRef loop = CFRunLoopGetMain();
    CFRunLoopPerformBlock(loop, kCFRunLoopCommonModes, ^{
        @autoreleasepool {
            run(job);
        }
        dispatch_semaphore_signal(done);
    });
    CFRunLoopWakeUp(loop);
    dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
    dispatch_release(done);
}
