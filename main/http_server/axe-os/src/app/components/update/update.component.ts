import { ChangeDetectionStrategy, Component, ViewChild } from '@angular/core';
import { Observable, switchMap, shareReplay, map, timer, distinctUntilChanged, finalize, catchError, EMPTY } from 'rxjs';
import { HttpErrorResponse, HttpEventType } from '@angular/common/http';
import { ToastrService } from '@openng/ngx-toastr';
import { FileUploadHandlerEvent, FileUpload } from '@openng/optimus-ui/fileupload';
import { GithubUpdateService } from 'src/app/services/github-update.service';
import { LoadingService } from 'src/app/services/loading.service';
import { SystemApiService } from 'src/app/services/system.service';
import { LocalStorageService } from 'src/app/local-storage.service';
import { ModalComponent } from '../modal/modal.component';

const IGNORE_RELEASE_CHECK_WARNING = 'IGNORE_RELEASE_CHECK_WARNING';

@Component({
  changeDetection: ChangeDetectionStrategy.Eager,
  standalone: false,
  selector: 'app-update',
  templateUrl: './update.component.html',
  styleUrls: ['./update.component.scss']
})
export class UpdateComponent {

  public firmwareUpdateProgress: number | null = null;
  public websiteUpdateProgress: number | null = null;

  public checkLatestRelease: boolean = false;
  public ignoreReleaseCheckWarning: boolean = false;
  public latestRelease$: Observable<any>;

  public info$: Observable<any>;

  @ViewChild('firmwareUpload') firmwareUpload!: FileUpload;
  @ViewChild('websiteUpload') websiteUpload!: FileUpload;

  @ViewChild(ModalComponent) modalComponent!: ModalComponent;

  constructor(
    private systemService: SystemApiService,
    private toastrService: ToastrService,
    private loadingService: LoadingService,
    private githubUpdateService: GithubUpdateService,
    private localStorageService: LocalStorageService,
  ) {
    this.latestRelease$ = this.githubUpdateService.getReleases().pipe(map(releases => {
      return releases[0];
    }));

    this.info$ = timer(0, 5000).pipe(
      switchMap(() => this.systemService.getInfo().pipe(catchError(() => EMPTY))),
      distinctUntilChanged((prev, curr) => JSON.stringify(prev) === JSON.stringify(curr)),
      shareReplay({ refCount: true, bufferSize: 1 })
    );
  }

  otaUpdate(event: FileUploadHandlerEvent) {
    this.upload(event, 'esp-miner.bin');
  }

  otaWWWUpdate(event: FileUploadHandlerEvent) {
    this.upload(event, 'www.bin');
  }

  private upload(event: FileUploadHandlerEvent, expected: 'esp-miner.bin' | 'www.bin') {
    const file = event.files[0];
    const web = expected === 'www.bin';
    (web ? this.websiteUpload : this.firmwareUpload).clear();
    if (!file || file.name !== expected || !file.size) {
      this.toastrService.error(`Select a non-empty ${expected} file.`);
      return;
    }
    if (this.websiteUpdateProgress !== null || this.firmwareUpdateProgress !== null) return;
    const progress = web ? 'websiteUpdateProgress' : 'firmwareUpdateProgress';
    this[progress] = 0;
    const request = web ? this.systemService.performWWWOTAUpdate(file) : this.systemService.performOTAUpdate(file);
    request.pipe(
      this.loadingService.lockUIUntilComplete(),
      finalize(() => { this[progress] = null; })
    ).subscribe({
      next: (result) => {
        if (result.type === HttpEventType.UploadProgress) {
          this[progress] = Math.min(100, Math.floor(100 * result.loaded / (result.total || file.size)));
        } else if (result.type === HttpEventType.Response && result.ok) {
          if (web) {
            this.toastrService.success('AxeOS installed. Reloading the interface…');
            setTimeout(() => window.location.reload(), 2000);
          } else {
            this.toastrService.success('Firmware verified. The miner is restarting.');
          }
        }
      },
      error: (err: HttpErrorResponse) => {
        const detail = typeof err.error === 'string' ? err.error : err.error?.message;
        this.toastrService.error(detail || err.message || 'Update failed. Check the connection and retry.');
      }
    });
  }

  // https://gist.github.com/elfefe/ef08e583e276e7617cd316ba2382fc40
  public simpleMarkdownParser(markdown: string): string {
    const toHTML = markdown
      .replace(/^#{1,6}\s+(.+)$/gim, '<h4 class="mt-2">$1</h4>') // Headlines
      .replace(/\*\*(.+?)\*\*|__(.+?)__/gim, '<b>$1</b>') // Bold text
      .replace(/\*(.+?)\*|_(.+?)_/gim, '<i>$1</i>') // Italic text
      .replace(/\[(.*?)\]\((.*?)\s?(?:"(.*?)")?\)/gm, '<a href="$2" class="underline text-white" target="_blank">$1</a>') // Markdown links
      .replace(/(https?:\/\/github\.com\/.+\/(.+[^\s])+)/gim, (match, p1, p2) => `<a href="${p1}" target="_blank">${match.includes('/pull/') ? '#' : ''}${p2}</a>`) // Regular links
      .replace(/@([^\s]+)/gim, ' <a href="https://github.com/$1" target="_blank">@$1</a> ') // Username links
      .replace(/^\s*[-+*]\s?(.+)$/gim, '<li>$1</li>') // Unordered list
      .replace(/`([^`]+)`/gim, '<code class="surface-100">$1</code>') // Code
      .replace(/\r\n\r\n/gim, '<br>'); // Breaks

    return toHTML.trim();
  }

  public handleReleaseCheck(): void {
    if (this.localStorageService.getBool(IGNORE_RELEASE_CHECK_WARNING)) {
      this.checkLatestRelease = true;
    } else {
      this.modalComponent.isVisible = true;
    }
  }

  public continueReleaseCheck(skipWarning: boolean): void {
    this.checkLatestRelease = true;
    this.modalComponent.isVisible = false;

    if (!skipWarning) {
      return;
    }

    this.localStorageService.setBool(IGNORE_RELEASE_CHECK_WARNING, true);
  }
}
