// Nexus Emu, por Jafeth.xn y ItsKroxz. GPL 2.0 o posterior.
#import "NexusMenu.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <WebKit/WebKit.h>

#include <string>

#include "Common/File/Path.h"
#include "Common/Log.h"
#include "UI/NexusBridge.h"

static NSString *const kScheme = @"nexus";

static NSString *ToNS(const std::string &text) {
	return [[NSString alloc] initWithBytes:text.data() length:text.size() encoding:NSUTF8StringEncoding] ?: @"";
}

static std::string FromJS(id value) {
	return [value isKindOfClass:[NSString class]] ? std::string([(NSString *)value UTF8String]) : std::string();
}

@interface NexusMenu () <WKScriptMessageHandler, WKURLSchemeHandler, WKNavigationDelegate, WKUIDelegate, UIDocumentPickerDelegate>
@end

@implementation NexusMenu {
	WKWebView *_web;
	UIViewController *_controller;
	NSMutableSet *_tasks;  // Peticiones sin contestar. Solo en el hilo principal.
	dispatch_queue_t _queue;
	BOOL _ready;
}

+ (instancetype)shared {
	static NexusMenu *menu;
	static dispatch_once_t once;
	dispatch_once(&once, ^{ menu = [[NexusMenu alloc] init]; });
	return menu;
}

- (instancetype)init {
	self = [super init];
	if (self) {
		_tasks = [NSMutableSet set];
		_queue = dispatch_queue_create("nexus.menu", DISPATCH_QUEUE_SERIAL);
		[UIDevice currentDevice].batteryMonitoringEnabled = YES;
		NSNotificationCenter *center = [NSNotificationCenter defaultCenter];
		[center addObserver:self selector:@selector(sendBattery) name:UIDeviceBatteryLevelDidChangeNotification object:nil];
		// Al volver de Archivos puede haber juegos nuevos.
		[center addObserver:self selector:@selector(sendLibrary) name:UIApplicationDidBecomeActiveNotification object:nil];
	}
	return self;
}

- (void)attachTo:(UIViewController *)controller {
	_controller = controller;
	if (!_web) {
		WKWebViewConfiguration *configuration = [[WKWebViewConfiguration alloc] init];
		[configuration setURLSchemeHandler:self forURLScheme:kScheme];
		[configuration.userContentController addScriptMessageHandler:self name:@"nexus"];
		configuration.allowsInlineMediaPlayback = YES;
		configuration.mediaTypesRequiringUserActionForPlayback = WKAudiovisualMediaTypeNone;
		_web = [[WKWebView alloc] initWithFrame:controller.view.bounds configuration:configuration];
		_web.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
		_web.navigationDelegate = self;
		_web.UIDelegate = self;
		_web.opaque = NO;
		_web.backgroundColor = [UIColor colorWithRed:0.012 green:0.027 blue:0.02 alpha:1.0];
		_web.scrollView.contentInsetAdjustmentBehavior = UIScrollViewContentInsetAdjustmentNever;
		_web.scrollView.scrollEnabled = NO;
		_web.allowsLinkPreview = NO;
		[_web loadRequest:[NSURLRequest requestWithURL:[NSURL URLWithString:@"nexus://app/menu.html"]]];
	}
	_web.frame = controller.view.bounds;
	[controller.view addSubview:_web];

	Nexus::SetMenuListener([](bool visible) {
		dispatch_async(dispatch_get_main_queue(), ^{ [[NexusMenu shared] show:visible]; });
	});
	Nexus::SetTouchListener([](const std::string &json) {
		NSString *text = ToNS(json);
		dispatch_async(dispatch_get_main_queue(), ^{
			NexusMenu *menu = [NexusMenu shared];
			[menu run:[NSString stringWithFormat:@"Nexus.touch(%@)", [menu literal:text]]];
		});
	});
}

- (void)show:(BOOL)visible {
	_web.hidden = !visible;
	[self run:[NSString stringWithFormat:@"Nexus.visible(%@)", visible ? @"true" : @"false"]];
	if (visible) {
		[self sendLibrary];  // Las partidas pueden haber cambiado.
	}
}

- (void)run:(NSString *)script {
	if (_ready) {
		[_web evaluateJavaScript:script completionHandler:nil];
	}
}

// Un texto como literal de JavaScript, entre comillas y con todo escapado.
- (NSString *)literal:(NSString *)text {
	NSData *data = [NSJSONSerialization dataWithJSONObject:@[ text ] options:0 error:nil];
	NSString *array = [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
	return [array substringWithRange:NSMakeRange(1, array.length - 2)];
}

- (void)toast:(NSString *)text {
	[self run:[NSString stringWithFormat:@"toast(%@)", [self literal:text]]];
}

- (void)sendBattery {
	const float level = [UIDevice currentDevice].batteryLevel;
	if (level >= 0.0f) {
		[self run:[NSString stringWithFormat:@"Nexus.setBattery(%d)", (int)lroundf(level * 100.0f)]];
	}
}

- (void)sendLibrary {
	if (!_ready) {
		return;
	}
	dispatch_async(_queue, ^{
		NSString *library = ToNS(Nexus::LibraryJSON());
		dispatch_async(dispatch_get_main_queue(), ^{
			[self run:[NSString stringWithFormat:@"Nexus.setLibrary(%@)", [self literal:library]]];
		});
	});
}

#pragma mark - Mensajes del menú

- (void)userContentController:(WKUserContentController *)userContentController didReceiveScriptMessage:(WKScriptMessage *)message {
	if (!message.frameInfo.isMainFrame || ![message.body isKindOfClass:[NSDictionary class]]) {
		return;
	}
	NSDictionary *body = message.body;
	const std::string type = FromJS(body[@"t"]);
	const std::string gameId = FromJS(body[@"id"]);
	const std::string profile = FromJS(body[@"profile"]);

	if (type == "ready") {
		_ready = YES;
		const std::string state = Nexus::GetState();
		if (!state.empty()) {
			[self run:[NSString stringWithFormat:@"Nexus.setState(%@)", [self literal:ToNS(state)]]];
		}
		[self run:@"Nexus.start()"];
		[self sendBattery];
		[self sendLibrary];
	} else if (type == "state") {
		const std::string data = FromJS(body[@"data"]);
		dispatch_async(_queue, ^{ Nexus::SetState(data); });
	} else if (type == "play") {
		// Por la misma cola que el estado, para que el juego arranque con los últimos ajustes.
		dispatch_async(_queue, ^{ Nexus::Boot(gameId, profile); });
	} else if (type == "reload") {
		[self sendLibrary];
	} else if (type == "import") {
		[self pickGames];
	} else if (type == "delsave" || type == "delgame") {
		dispatch_async(_queue, ^{
			const bool ok = type == "delsave" ? Nexus::DeleteSaves(gameId, profile) : Nexus::DeleteGame(gameId);
			dispatch_async(dispatch_get_main_queue(), ^{
				[self toast:ok ? @"Borrado" : @"No se pudo borrar"];
				[self sendLibrary];
			});
		});
	}
}

#pragma mark - Añadir juegos

- (void)pickGames {
	// Se puede elegir cualquier archivo: iOS no conoce la mayoría de los formatos de juegos.
	UIDocumentPickerViewController *picker = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[ UTTypeItem ] asCopy:YES];
	picker.allowsMultipleSelection = YES;
	picker.delegate = self;
	[_controller presentViewController:picker animated:YES completion:nil];
}

- (void)documentPicker:(UIDocumentPickerViewController *)controller didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls {
	[self importCopies:urls];
}

// Estos archivos ya son copias nuestras, así que se mueven.
- (void)importCopies:(NSArray<NSURL *> *)urls {
	if (urls.count == 0) {
		return;
	}
	[self run:@"Nexus.busy('Añadiendo… No cierres la app')"];
	dispatch_async(_queue, ^{
		std::string error;
		for (NSURL *url in urls) {
			const std::string result = Nexus::ImportFile(Path(std::string(url.fileSystemRepresentation)));
			if (!result.empty()) {
				error = result;
			}
		}
		dispatch_async(dispatch_get_main_queue(), ^{
			// El menú abre el juego nuevo cuando llega la lista, o enseña el error.
			[self run:[NSString stringWithFormat:@"Nexus.imported(%@)", [self literal:ToNS(error)]]];
			[self sendLibrary];
		});
	});
}

- (BOOL)importContexts:(NSSet<UIOpenURLContext *> *)contexts {
	NSMutableArray<NSURL *> *files = [NSMutableArray array];
	for (UIOpenURLContext *context in contexts) {
		if (context.URL.isFileURL) {
			[files addObject:context.URL];
		}
	}
	if (files.count == 0) {
		return NO;
	}
	dispatch_async(_queue, ^{
		NSFileManager *manager = [NSFileManager defaultManager];
		NSString *folder = [NSTemporaryDirectory() stringByAppendingPathComponent:[NSUUID UUID].UUIDString];
		[manager createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:nil error:nil];
		NSMutableArray<NSURL *> *copies = [NSMutableArray array];
		for (NSURL *file in files) {
			const BOOL access = [file startAccessingSecurityScopedResource];
			NSURL *copy = [NSURL fileURLWithPath:[folder stringByAppendingPathComponent:file.lastPathComponent]];
			NSError *coordinatorError = nil;
			[[[NSFileCoordinator alloc] init] coordinateReadingItemAtURL:file options:0 error:&coordinatorError byAccessor:^(NSURL *readable) {
				if ([manager copyItemAtURL:readable toURL:copy error:nil]) {
					[copies addObject:copy];
				}
			}];
			if (access) {
				[file stopAccessingSecurityScopedResource];
			}
		}
		dispatch_async(dispatch_get_main_queue(), ^{ [self importCopies:copies]; });
	});
	return YES;
}

#pragma mark - Archivos del menú

- (void)webView:(WKWebView *)webView startURLSchemeTask:(id<WKURLSchemeTask>)task {
	[_tasks addObject:task];
	NSURL *url = task.request.URL;
	NSString *path = url.path;
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
		NSData *data = nil;
		NSString *type = @"application/octet-stream";
		const BOOL art = [path hasPrefix:@"/fondo/"];
		if (art || [path hasPrefix:@"/icono/"]) {
			std::string png;
			const std::string gameId([path substringFromIndex:7].UTF8String);
			if (art ? Nexus::ReadArt(gameId, &png) : Nexus::ReadIcon(gameId, &png)) {
				data = [NSData dataWithBytes:png.data() length:png.size()];
				type = @"image/png";
			}
		} else if (![path containsString:@".."]) {
			NSString *root = [[NSBundle mainBundle].resourcePath stringByAppendingPathComponent:@"assets/nexus"];
			data = [NSData dataWithContentsOfFile:[root stringByAppendingPathComponent:path]];
			type = @{ @"html" : @"text/html", @"css" : @"text/css", @"js" : @"text/javascript", @"webp" : @"image/webp" }[path.pathExtension] ?: type;
		}
		dispatch_async(dispatch_get_main_queue(), ^{
			if (![self->_tasks containsObject:task]) {
				return;  // La página ya no lo quiere, y contestar cerraría la app.
			}
			[self->_tasks removeObject:task];
			NSDictionary *headers = @{ @"Content-Type" : type, @"Content-Length" : @(data.length).stringValue };
			[task didReceiveResponse:[[NSHTTPURLResponse alloc] initWithURL:url statusCode:data ? 200 : 404 HTTPVersion:@"HTTP/1.1" headerFields:headers]];
			[task didReceiveData:data ?: [NSData data]];
			[task didFinish];
		});
	});
}

- (void)webView:(WKWebView *)webView stopURLSchemeTask:(id<WKURLSchemeTask>)task {
	[_tasks removeObject:task];
}

#pragma mark - Enlaces

- (void)webView:(WKWebView *)webView decidePolicyForNavigationAction:(WKNavigationAction *)action decisionHandler:(void (^)(WKNavigationActionPolicy))decisionHandler {
	NSURL *url = action.request.URL;
	if ([url.scheme isEqualToString:kScheme]) {
		decisionHandler(WKNavigationActionPolicyAllow);
		return;
	}
	if ([url.scheme isEqualToString:@"https"]) {
		[[UIApplication sharedApplication] openURL:url options:@{} completionHandler:nil];
	}
	decisionHandler(WKNavigationActionPolicyCancel);
}

// Si iOS cierra la página por falta de memoria (jugando, por ejemplo), se vuelve a abrir.
- (void)webViewWebContentProcessDidTerminate:(WKWebView *)webView {
	_ready = NO;
	[webView loadRequest:[NSURLRequest requestWithURL:[NSURL URLWithString:@"nexus://app/menu.html"]]];
}

@end
