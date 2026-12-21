/*
 * The Mac's menu bar for the window's commands (menu.c's menus): File,
 * View, Command and Disks after SDL's application menu. An item's key is
 * HOST_KEYS+key (Ctrl+Cmd: the machines get Cmd alone), shown in the menu;
 * the menu takes it before the window, and runs the same command the
 * window's key would. Items run through the main thread's SDL events
 * (emu_command_async()), not inside Cocoa's menu tracking; their ticks
 * and greying come from emu_command_checked()/_enabled() as the menu
 * opens, the Disks menu made again from the drives each time.
 */
#import <Cocoa/Cocoa.h>
#include "emu_internal.h"

/* A drive's command in a tag: the command in the low byte, the drive above */
static NSInteger tag_for(emu_cmd_t cmd, int drive)
{
    return (NSInteger)cmd | ((NSInteger)drive << 8);
}

@interface SdlemuMenus : NSObject <NSMenuDelegate, NSMenuItemValidation>
@property(strong) NSMenu *disks;
@end

@implementation SdlemuMenus

- (void)run:(NSMenuItem *)item
{
    // SDL already delivered this key to host_key() before AppKit
    // resolved the menu equivalent. A second toggle cancels the first.
    if (NSApp.currentEvent.type == NSEventTypeKeyDown &&
        (item.tag & 0xFF) == CMD_SETUP && [NSApp.currentEvent.charactersIgnoringModifiers.lowercaseString isEqualToString:@"m"]) {
        return;
    }
    emu_command_async((emu_cmd_t)(item.tag & 0xFF), (int)(item.tag >> 8));
}

- (BOOL)validateMenuItem:(NSMenuItem *)item
{
    emu_cmd_t cmd = (emu_cmd_t)(item.tag & 0xFF);
    int drive = (int)(item.tag >> 8);
    item.state = emu_command_checked(cmd, drive) ? NSControlStateValueOn : NSControlStateValueOff;
    return emu_command_enabled(cmd, drive);
}

- (NSMenuItem *)item:(const emu_menu_item_t *)it drive:(int)drive
{
    NSString *key = it->key ? [[NSString stringWithFormat:@"%c", it->key] lowercaseString] : @"";
    NSMenuItem *item = [[NSMenuItem alloc] initWithTitle:@(it->label) action:@selector(run:) keyEquivalent:key];
    if (it->key) {
        item.keyEquivalentModifierMask = NSEventModifierFlagControl | NSEventModifierFlagCommand;
    }
    item.target = self;
    item.tag = tag_for(it->cmd, drive);
    return item;
}

/* The Disks menu: a drive's line (its image) and its commands under it */
- (void)menuNeedsUpdate:(NSMenu *)menu
{
    if (menu != self.disks) {
        return;
    }
    [menu removeAllItems];
    int drives = emu_drive_count();
    for (int d = 0; d < drives; d++) {
        char label[256];
        emu_drive_menu_label(d, label, sizeof(label));
        NSMenuItem *drive = [[NSMenuItem alloc] initWithTitle:@(label) action:nil keyEquivalent:@""];
        NSMenu *sub = [[NSMenu alloc] initWithTitle:@(label)];
        sub.autoenablesItems = YES;
        for (int i = 0; i < emu_drive_item_count; i++) {
            if (emu_drive_items[i].cmd == CMD_NEW_DISK && !emu_command_enabled(CMD_NEW_DISK, d)) {
                continue;               /* (a drive that takes no blank disk) */
            }
            [sub addItem:[self item:&emu_drive_items[i] drive:d]];
        }
        drive.submenu = sub;
        [menu addItem:drive];
    }
    if (drives == 0) {
        NSMenuItem *none = [[NSMenuItem alloc] initWithTitle:@"No drives" action:nil keyEquivalent:@""];
        none.enabled = NO;
        [menu addItem:none];
    }
}

@end

static SdlemuMenus *s_menus;

void menu_mac_install(void)
{
    @autoreleasepool {
        NSMenu *bar = [NSApp mainMenu];
        if (bar == nil) {
            bar = [[NSMenu alloc] init];
            [NSApp setMainMenu:bar];
        }
        s_menus = [[SdlemuMenus alloc] init];
        NSInteger at = bar.numberOfItems > 0 ? 1 : 0;       /* after the application's menu */
        for (int m = 0; m < emu_menu_count; m++) {
            NSString *title = @(emu_menus[m].title);
            NSMenu *menu = [[NSMenu alloc] initWithTitle:title];
            menu.autoenablesItems = YES;
            for (int i = 0; i < emu_menus[m].count; i++) {
                const emu_menu_item_t *it = &emu_menus[m].items[i];
                if (it->cmd == CMD_NONE) {
                    [menu addItem:[NSMenuItem separatorItem]];
                } else if (it->cmd == CMD_EXIT) {
                    /* Exit: Cmd+Q, as the application menu's Quit (Ctrl+Cmd+Q
                     * is macOS's Lock Screen)
                     */
                    NSMenuItem *item = [[NSMenuItem alloc] initWithTitle:@(it->label) action:@selector(run:)
                                                           keyEquivalent:@"q"];
                    item.keyEquivalentModifierMask = NSEventModifierFlagCommand;
                    item.target = s_menus;
                    item.tag = tag_for(it->cmd, 0);
                    [menu addItem:item];
                } else {
                    [menu addItem:[s_menus item:it drive:0]];
                }
            }
            NSMenuItem *top = [[NSMenuItem alloc] initWithTitle:title action:nil keyEquivalent:@""];
            top.submenu = menu;
            [bar insertItem:top atIndex:at++];
        }
        if (emu_drive_count() > 0) {
            NSMenu *disks = [[NSMenu alloc] initWithTitle:@"Disks"];
            disks.delegate = s_menus;
            s_menus.disks = disks;
            NSMenuItem *top = [[NSMenuItem alloc] initWithTitle:@"Disks" action:nil keyEquivalent:@""];
            top.submenu = disks;
            [bar insertItem:top atIndex:at++];
        }
    }
}
