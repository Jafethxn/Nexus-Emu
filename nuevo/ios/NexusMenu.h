// Nexus Emu, por Jafeth.xn y ItsKroxz. GPL 2.0 o posterior.
#pragma once

#import <UIKit/UIKit.h>

// El menú de Nexus Emu: una página local (assets/nexus) encima del emulador.
@interface NexusMenu : NSObject

+ (instancetype)shared;
- (void)attachTo:(UIViewController *)controller;
// Añade a la biblioteca los juegos abiertos desde otra app. NO si no había ninguno.
- (BOOL)importContexts:(NSSet<UIOpenURLContext *> *)contexts;

@end
